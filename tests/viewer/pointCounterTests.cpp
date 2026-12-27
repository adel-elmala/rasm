#include "viewer/pointCounter.h"

#include "doctest/doctest.h"

#include <vector>

namespace
{
    constexpr double EAST = 500000.0;

    // A root around x = 0 to 20, and a child for each half: 10 points each along x, a metre apart, from 0.5 on.
    std::vector<rasm::PointCloudNode> makeOctree()
    {
        std::vector<rasm::PointCloudNode> nodes(3);
        const double middles[3] = {10.0, 5.0, 15.0};
        for (uint32_t n = 0; n < 3; ++n)
        {
            nodes[n].center = nodes[n].boundsCenter = {EAST + middles[n], 0.0, 0.0};
            nodes[n].boundsRadius = n == 0 ? 10.0 : 5.0;
            nodes[n].parent = n == 0 ? rasm::POINT_NODE_NONE : 0;
            nodes[n].pointCount = 10;
        }
        return nodes;
    }

    // Of the classes 2 and 6 in turns.
    viewer::NodePoints makePoints()
    {
        viewer::NodePoints points;
        points.scalarCount = 3;
        for (int i = 0; i < 10; ++i)
        {
            points.positions.emplace_back(static_cast<float>(i) - 4.5f, 0.0f, 0.0f);
            points.scalars.insert(points.scalars.end(), {0.0f, 100.0f, i % 2 == 0 ? 2.0f : 6.0f});
        }
        return points;
    }

    // Keeps what is east of x.
    rasm::ClipPlanes makeCutAt(double x)
    {
        rasm::ClipPlanes planes;
        planes.count = 1;
        planes.planes[0] = {.point = {EAST + x, 0.0, 0.0}, .normal = {1.0f, 0.0f, 0.0f}};
        return planes;
    }

    void run(viewer::PointCounter &counter, const std::vector<rasm::PointCloudNode> &octree)
    {
        for (uint32_t node = counter.next(); node != rasm::POINT_NODE_NONE; node = counter.next())
            counter.add(octree[node], makePoints());
    }
}

TEST_CASE("A count reads only the nodes that the cut keeps something of, and counts what it keeps")
{
    const std::vector<rasm::PointCloudNode> octree = makeOctree();
    viewer::PointCounter counter;
    CHECK_FALSE(counter.isDone());
    counter.start(octree, makeCutAt(11.0));
    CHECK(counter.isRunning());
    CHECK(counter.getAllPoints() == 20); // the root and its eastern child
    run(counter, octree);
    REQUIRE(counter.isDone());
    // The root's points 10 + i - 4.5 from 11 on: i = 6 to 9. The child's 15 + i - 4.5: i = 1 to 9.
    CHECK(counter.getCounts().total == 4 + 9);
    CHECK(counter.getCounts().classes[2] == 2 + 4);
    CHECK(counter.getCounts().classes[6] == 2 + 5);
    CHECK(counter.getCounts().missingNodes == 0);
}

TEST_CASE("Without a cut every point counts, and a new count forgets the old one")
{
    const std::vector<rasm::PointCloudNode> octree = makeOctree();
    viewer::PointCounter counter;
    for (int i = 0; i < 2; ++i)
    {
        counter.start(octree, {});
        run(counter, octree);
        CHECK(counter.getCounts().total == 30);
    }
    counter.stop();
    CHECK_FALSE(counter.isRunning());
    CHECK_FALSE(counter.isDone());
}

TEST_CASE("A node that could not be read is told, and a cut that keeps nothing has a count of 0")
{
    const std::vector<rasm::PointCloudNode> octree = makeOctree();
    viewer::PointCounter counter;
    counter.start(octree, {});
    counter.next();
    counter.add(octree[0], {});
    CHECK(counter.getCounts().missingNodes == 1);
    CHECK(counter.isRunning());

    counter.start(octree, makeCutAt(30.0));
    CHECK(counter.next() == rasm::POINT_NODE_NONE);
    CHECK(counter.isDone());
    CHECK(counter.getCounts().total == 0);
}
