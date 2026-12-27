// clang-format off
#pragma once

#include "scan.h"

#include "rasm/rasm.h"

#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

namespace viewer
{

    struct ReadNode
    {
        uint32_t                            node            = 0;
        std::vector<rasm::MeshBuild>        chunks;                         // none for a node without points
        PointClasses                        classes;
        bool                                read            = false;        // false: the file could not give it
    };

    // Reads a scan's nodes in the background and builds their chunks: on threads, or in a web page (web/nodeReader.cpp) in
    // workers. The scan outlives it.
    class NodeReader
    {
    public:
        explicit                            NodeReader(Scan& scan);
                                            ~NodeReader();                  // stops the reads, and waits for that
                                            NodeReader(const NodeReader&) = delete;
        NodeReader&                         operator=(const NodeReader&) = delete;
        void                                read(const std::vector<uint32_t>& nodes);
        // Once a frame: the nodes that are ready. In a page only as many as fit in a few milliseconds.
        void                                take(std::vector<ReadNode>& ready);
        // The connection to the scan's server was lost, and is tried again.
        bool                                isWaiting() const;

    private:
        Scan&                               scan;
#if defined(__EMSCRIPTEN__)
        struct Retry
        {
            uint32_t                        node            = 0;
            double                          time            = 0.0;          // when, in the page's milliseconds
        };

        std::vector<Retry>                  retries;
        double                              retryWait       = 0.0;          // the last one, 0 while the server answers
#else
        void                                work();                         // a thread's loop

        std::mutex                          mutex;                          // queued, done and stop
        std::condition_variable             wake;
        std::deque<uint32_t>                queued;
        std::vector<ReadNode>               done;
        bool                                stop            = false;
        std::vector<std::thread>            threads;
#endif
    };

}
// clang-format on
