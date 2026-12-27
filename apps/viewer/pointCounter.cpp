#include "pointCounter.h"

#include "cut.h"

namespace viewer
{
    namespace
    {
        // Under way at once: enough for every reader, few enough that their points take little memory.
        constexpr size_t MAX_ASKED = 12;
    }

    void PointCounter::start(const std::vector<rasm::PointCloudNode> &octree, const rasm::ClipPlanes &cut)
    {
        stop();
        started = true;
        planes = cut;
        // A node comes before its children, and its sphere holds theirs.
        std::vector<bool> kept(octree.size(), false);
        for (uint32_t n = 0; n < octree.size(); ++n)
        {
            const rasm::PointCloudNode &node = octree[n];
            kept[n] = (node.parent == rasm::POINT_NODE_NONE || kept[node.parent]) && !isCutAway(planes, node.boundsCenter, node.boundsRadius);
            if (!kept[n] || node.pointCount == 0)
                continue;
            nodes.push_back(n);
            allPoints += node.pointCount;
        }
    }

    void PointCounter::stop()
    {
        *this = {};
    }

    uint32_t PointCounter::next()
    {
        if (askedNodes == nodes.size() || askedNodes - doneNodes >= MAX_ASKED)
            return rasm::POINT_NODE_NONE;
        return nodes[askedNodes++];
    }

    void PointCounter::add(const rasm::PointCloudNode &node, const NodePoints &points)
    {
        ++doneNodes;
        readPoints += node.pointCount;
        counts.missingNodes += points.positions.empty() ? 1 : 0;
        const bool classified = points.scalarCount > CLASS_SCALAR;
        for (size_t i = 0; i < points.positions.size(); ++i)
        {
            if (isCutAway(planes, node.center + glm::dvec3(points.positions[i]), 0.0))
                continue;
            ++counts.total;
            if (classified)
                ++counts.classes[static_cast<uint8_t>(points.scalars[i * points.scalarCount + CLASS_SCALAR])];
        }
    }
}
