// clang-format off
#pragma once

#include "scan.h"

#include "rasm/rasm.h"

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace viewer
{

    constexpr uint32_t                      BUILD_THREADS   = 4;
    constexpr uint32_t                      WEB_THREADS     = 8;            // most of their time they wait for the server

    // Draws a scan in a scene: the octree's nodes the view needs, streamed into GPU memory under a budget. Each node adds
    // detail to its parent, fades in once it is there, and out before it goes.
    class ScanView
    {
    public:
                                            ScanView(rasm::Engine& engine, rasm::SceneHandle scene, rasm::MaterialHandle material, std::unique_ptr<Scan> scan, uint64_t memoryBudget);
                                            ~ScanView();
                                            ScanView(const ScanView&) = delete;
        ScanView&                           operator=(const ScanView&) = delete;
        // Once a frame, before Engine::render: picks the nodes this view needs, and moves the fades by seconds.
        void                                update(const rasm::View& view, double seconds);
        const Scan&                         getScan() const;
        // Every node the last update asked for is drawn, or does not fit the budget.
        bool                                isComplete() const;
        uint64_t                            getDrawnPoints() const;         // of the nodes the last update drew
        uint32_t                            getFailedNodes() const;         // that the file could not give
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

        struct BuildJob
        {
            uint32_t                        node            = 0;
            std::vector<rasm::MeshBuild>    chunks;
            bool                            read            = false;
        };

        void                                want(uint32_t node);
        void                                build();                        // a build thread's loop

        rasm::Engine&                       engine;
        rasm::MaterialHandle                material;
        std::unique_ptr<Scan>               scan;
        rasm::TileStreamer                  streamer;
        std::vector<Node>                   nodes;                          // the octree's, by index
        std::vector<uint32_t>               nodeOfTile;                     // by TileHandle::index
        std::vector<rasm::TileHandle>       wanted;
        std::vector<uint32_t>               wantedNodes;
        uint32_t                            updates         = 0;
        uint64_t                            drawnPoints     = 0;
        uint32_t                            failedNodes     = 0;
        bool                                complete        = false;
        std::mutex                          mutex;                          // queued, built and stop
        std::condition_variable             wake;
        std::deque<uint32_t>                queued;
        std::vector<BuildJob>               built;
        bool                                stop            = false;
        std::vector<std::thread>            threads;
    };

}
// clang-format on
