#include "viewer/cut.h"

#include "doctest/doctest.h"

#include <cmath>
#include <limits>

namespace
{
    // 400 wide, 200 long, from 100 to 160 high, a million east.
    viewer::ScanFacts makeScan()
    {
        viewer::ScanFacts scan;
        scan.viewCenter = glm::dvec3(1000000.0, 5000.0, 130.0);
        scan.viewRadius = 225.0;
        scan.heights = {.min = 100.0f, .max = 160.0f};
        scan.ground.fill(glm::vec3(std::numeric_limits<float>::quiet_NaN()));
        scan.ground[0] = glm::vec3(-200.0f, -100.0f, 0.0f);
        scan.ground[1] = glm::vec3(200.0f, 100.0f, 0.0f);
        return scan;
    }

    bool isKept(const viewer::Cut &cut, const viewer::ScanFacts &scan, const glm::dvec3 &offset)
    {
        return !viewer::isCutAway(viewer::getClipPlanes(cut, scan), scan.viewCenter + offset, 0.0);
    }
}

TEST_CASE("A new cut cuts nothing, and its box is around the middle half of the scan at its whole height")
{
    const viewer::ScanFacts scan = makeScan();
    viewer::Cut cut = viewer::makeCut(scan);
    CHECK(viewer::getClipPlanes(cut, scan).count == 0);
    cut.box = true;
    CHECK(viewer::getClipPlanes(cut, scan).count == 6);
    CHECK(isKept(cut, scan, {99.0, 49.0, 31.0}));
    CHECK(isKept(cut, scan, {-99.0, -49.0, -31.0}));
    CHECK_FALSE(isKept(cut, scan, {101.0, 0.0, 0.0}));
    CHECK_FALSE(isKept(cut, scan, {0.0, -51.0, 0.0}));
}

TEST_CASE("A box turns as a compass does, and a side that moves leaves the other one where it is")
{
    const viewer::ScanFacts scan = makeScan();
    viewer::Cut cut = viewer::makeCut(scan);
    cut.box = true;
    cut.boxTurn = 90.0f; // its north side looks east
    CHECK(isKept(cut, scan, {0.0, 99.0, 0.0}));
    CHECK_FALSE(isKept(cut, scan, {99.0, 0.0, 0.0}));
    viewer::moveBoxSide(cut, 1, 1.0, 60.0, 1.0);
    CHECK(isKept(cut, scan, {109.0, 0.0, 0.0}));
    CHECK_FALSE(isKept(cut, scan, {111.0, 0.0, 0.0}));
    CHECK(isKept(cut, scan, {-49.0, 0.0, 0.0}));
    CHECK_FALSE(isKept(cut, scan, {-51.0, 0.0, 0.0}));
    // Pushed past the other side it stops.
    viewer::moveBoxSide(cut, 1, 1.0, -1000.0, 1.0);
    CHECK(cut.boxHalfSize.y == doctest::Approx(0.5));
    CHECK(isKept(cut, scan, {-49.5, 0.0, 0.0}));
}

TEST_CASE("A plane keeps the north side, a tilted one what is under it, and it can keep the other side")
{
    const viewer::ScanFacts scan = makeScan();
    viewer::Cut cut = viewer::makeCut(scan);
    cut.plane = true;
    cut.planeOffset = 10.0;
    CHECK(viewer::getClipPlanes(cut, scan).count == 1);
    CHECK(isKept(cut, scan, {0.0, 11.0, 0.0}));
    CHECK_FALSE(isKept(cut, scan, {0.0, 9.0, 0.0}));
    cut.planeTurn = 90.0f;
    CHECK(isKept(cut, scan, {11.0, 0.0, 0.0}));
    CHECK_FALSE(isKept(cut, scan, {9.0, 0.0, 0.0}));
    cut.planeTilt = 90.0f;
    cut.planeOffset = -5.0;
    CHECK(isKept(cut, scan, {0.0, 0.0, 4.0}));
    CHECK_FALSE(isKept(cut, scan, {0.0, 0.0, 6.0}));
    cut.planeFlipped = true;
    cut.planeOffset = 5.0;
    CHECK(isKept(cut, scan, {0.0, 0.0, 6.0}));
    CHECK_FALSE(isKept(cut, scan, {0.0, 0.0, 4.0}));
}

TEST_CASE("A sphere is cut away only when none of it is kept")
{
    const viewer::ScanFacts scan = makeScan();
    viewer::Cut cut = viewer::makeCut(scan);
    cut.box = true;
    cut.plane = true;
    const rasm::ClipPlanes planes = viewer::getClipPlanes(cut, scan);
    CHECK(planes.count == 7);
    CHECK_FALSE(viewer::isCutAway(planes, scan.viewCenter + glm::dvec3(110.0, 0.0, 0.0), 11.0));
    CHECK(viewer::isCutAway(planes, scan.viewCenter + glm::dvec3(110.0, 0.0, 0.0), 9.0));
    CHECK(viewer::isCutAway(planes, scan.viewCenter + glm::dvec3(0.0, -20.0, 0.0), 19.0));
}
