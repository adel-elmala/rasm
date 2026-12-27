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

    struct ReadPoints
    {
        uint32_t                            request         = 0;            // NodeReader::readPoints', not 0
        uint32_t                            node            = 0;
        NodePoints                          points;                         // none when the file could not give them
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
        // The same for a node's points as the file has them. first: before all that waits, else after it and after
        // what read asks for later.
        void                                readPoints(uint32_t request, uint32_t node, bool first);
        void                                dropPoints();                   // the ones that wait and are not first
        void                                takePoints(std::vector<ReadPoints>& ready);
        // The connection to the scan's server was lost, and is tried again.
        bool                                isWaiting() const;

    private:
        Scan&                               scan;
#if defined(__EMSCRIPTEN__)
        struct Retry
        {
            uint32_t                        node            = 0;
            uint32_t                        request         = 0;            // 0 for a node to draw
            bool                            first           = false;
            double                          time            = 0.0;          // when, in the page's milliseconds
        };

        std::vector<Retry>                  retries;
        std::vector<ReadPoints>             donePoints;
        double                              retryWait       = 0.0;          // the last one, 0 while the server answers
#else
        struct Job
        {
            uint32_t                        node            = 0;
            uint32_t                        request         = 0;            // 0 for a node to draw
        };

        void                                work();                         // a thread's loop

        std::mutex                          mutex;                          // queued, later, done, donePoints and stop
        std::condition_variable             wake;
        std::deque<Job>                     queued;
        std::deque<Job>                     later;                          // once queued is empty
        std::vector<ReadNode>               done;
        std::vector<ReadPoints>             donePoints;
        bool                                stop            = false;
        std::vector<std::thread>            threads;
#endif
    };

}
// clang-format on
