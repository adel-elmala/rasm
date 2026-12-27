// clang-format off
#pragma once

#include "scan.h"

#include "rasm/clipPlanes.h"
#include "rasm/pointCloudOctree.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace viewer
{

    struct PointCounts
    {
        uint64_t                            total           = 0;
        std::array<uint64_t, 256>           classes         = {};           // by class, as far as the scan has them
        uint32_t                            missingNodes    = 0;            // that the file could not give: there are more points
    };

    // Counts the points that a cut keeps, all of them and not only the ones that are drawn: node by node, as the reader
    // brings them.
    class PointCounter
    {
    public:
        // Forgets what it counted, and lists the nodes to read.
        void                                start(const std::vector<rasm::PointCloudNode>& octree, const rasm::ClipPlanes& cut);
        void                                stop();
        // The next node to read, POINT_NODE_NONE when every one was given out or enough are under way.
        uint32_t                            next();
        void                                add(const rasm::PointCloudNode& node, const NodePoints& points);

        bool                                isRunning() const { return doneNodes < nodes.size(); }
        // Everything was counted since start.
        bool                                isDone() const { return started && !isRunning(); }
        uint64_t                            getReadPoints() const { return readPoints; }
        uint64_t                            getAllPoints() const { return allPoints; }          // that it reads: more than it keeps
        const rasm::ClipPlanes&             getPlanes() const { return planes; }
        const PointCounts&                  getCounts() const { return counts; }

    private:
        bool                                started         = false;
        rasm::ClipPlanes                    planes;
        std::vector<uint32_t>               nodes;                          // the ones to read
        size_t                              askedNodes      = 0;
        size_t                              doneNodes       = 0;
        uint64_t                            readPoints      = 0;
        uint64_t                            allPoints       = 0;
        PointCounts                         counts;
    };

}
// clang-format on
