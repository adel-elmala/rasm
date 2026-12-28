#include "viewer/shareLink.h"

#include "doctest/doctest.h"

#include <limits>
#include <string>

namespace
{
    viewer::ScanFacts makeScan(bool earthCentered)
    {
        viewer::ScanFacts scan;
        scan.viewCenter = earthCentered ? glm::dvec3(4197192.5, 167858.1, 4785838.6) : glm::dvec3(636000.0, 849000.0, 450.0);
        scan.viewRadius = 2000.0;
        scan.heights = {.min = 400.0f, .max = 600.0f};
        scan.ground.fill(glm::vec3(std::numeric_limits<float>::quiet_NaN()));
        scan.ground[0] = glm::vec3(-1000.0f, -1000.0f, 0.0f);
        scan.ground[1] = glm::vec3(1000.0f, 1000.0f, 0.0f);
        if (!earthCentered)
            return scan;
        scan.earthCentered = true;
        scan.up = glm::normalize(scan.viewCenter);
        scan.north = glm::normalize(glm::dvec3(0.0, 0.0, 1.0) - scan.up.z * scan.up);
        return scan;
    }

    // Everything a view can have.
    viewer::SharedView makeView(const viewer::ScanFacts &scan)
    {
        viewer::SharedView view;
        view.scan = "https://example.com/a folder/s&c#n.copc.laz?key=1&b=2";
        view.hasCamera = true;
        view.eye = scan.viewCenter + glm::dvec3(10.125, -900.5, 300.25);
        view.center = scan.viewCenter + glm::dvec3(1.0, 2.0, 3.0);
        view.color = viewer::ColorMode::CLASS;
        viewer::Cut cut = viewer::makeCut(scan);
        cut.box = true;
        cut.boxCenter = glm::dvec3(30.0, -40.0, 5.0);
        cut.boxHalfSize = glm::dvec3(100.0, 50.0, 25.0);
        cut.boxTurn = -33.5f;
        cut.plane = true;
        cut.planeOffset = 12.5;
        cut.planeTurn = 120.0f;
        cut.planeTilt = 30.0f;
        cut.planeFlipped = true;
        viewer::shareCut(cut, scan, view);
        view.measurements = {{.points = {{1.5, 2.25, 3.0}, {-4.0, 5.0, 6.0}}}, {.points = {{0.0, 0.0, 0.0}, {1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}}, .area = true}};
        view.utmZone = 33;
        view.utmSouth = true;
        view.terrain = false;
        return view;
    }

    bool isNear(const glm::dvec3 &a, const glm::dvec3 &b, double most)
    {
        return glm::length(a - b) <= most;
    }
}

TEST_CASE("A link opens the view it was made from, whatever is in the scan's address")
{
    const viewer::SharedView view = makeView(makeScan(false));
    const std::string link = viewer::writeLink(viewer::VIEWER_PAGE, view);
    CHECK(viewer::isViewerLink(link));
    CHECK(link.find('?') == std::string::npos);
    CHECK(link.find(' ') == std::string::npos);
    CHECK(link.rfind('#') == std::string(viewer::VIEWER_PAGE).size());

    const viewer::SharedView read = viewer::readLink(link);
    CHECK(read.scan == view.scan);
    CHECK(read.hasCamera);
    CHECK(isNear(read.eye, view.eye, 1e-4));
    CHECK(isNear(read.center, view.center, 1e-4));
    CHECK(read.color == view.color);
    CHECK(read.utmZone == 33);
    CHECK(read.utmSouth);
    CHECK(read.map);
    CHECK_FALSE(read.terrain);
    REQUIRE(read.measurements.size() == 2);
    CHECK_FALSE(read.measurements[0].area);
    CHECK(read.measurements[0].points == view.measurements[0].points);
    CHECK(read.measurements[1].area);
    CHECK(read.measurements[1].points == view.measurements[1].points);
}

TEST_CASE("A link's cut keeps the same part of a scan, also where another machine finds another middle for it")
{
    for (const bool earthCentered : {false, true})
    {
        const viewer::ScanFacts scan = makeScan(earthCentered);
        viewer::ScanFacts other = scan;
        other.viewCenter += 3.0 * viewer::getScanAxes(scan).east;
        const viewer::SharedView view = makeView(scan);
        const viewer::SharedView read = viewer::readLink(viewer::writeLink(viewer::VIEWER_PAGE, view));
        const viewer::Cut cut = viewer::getSharedCut(read, other);
        CHECK(cut.box);
        CHECK(cut.plane);
        CHECK(cut.planeFlipped);
        CHECK(cut.boxTurn == doctest::Approx(-33.5));
        CHECK(isNear(cut.boxHalfSize, glm::dvec3(100.0, 50.0, 25.0), 1e-3));
        CHECK(isNear(viewer::getBoxCenter(cut, other), view.boxCenter, 1e-3));
        // The plane is the same one when the old one's point is on it.
        const glm::dvec3 normal = viewer::getPlaneNormal(cut, viewer::getScanAxes(other));
        CHECK(std::abs(glm::dot(view.planePoint - viewer::getPlaneCenter(cut, other), normal)) < 1e-3);
    }
}

TEST_CASE("A link to a file has its name and no place on the sender's computer, and no link opens a file here")
{
    viewer::SharedView view;
    view.file = "my scan.laz";
    const viewer::SharedView read = viewer::readLink(viewer::writeLink(viewer::VIEWER_PAGE, view));
    CHECK(read.scan.empty());
    CHECK(read.file == "my scan.laz");
    CHECK_FALSE(read.hasCamera);
    CHECK_FALSE(read.cut.box);
    CHECK_FALSE(read.cut.plane);
    CHECK(viewer::readLink("https://a.b/rasm_viewer.html#scan=/etc/passwd").scan.empty());
    CHECK(viewer::readLink("https://a.b/rasm_viewer.html#scan=file:///etc/passwd").scan.empty());
}

TEST_CASE("The page's older addresses open their scan, and a scan's address is no link")
{
    CHECK(viewer::readLink("http://localhost:8125/live/rasm_viewer.html?scan=https://a.b/c.copc.laz").scan == "https://a.b/c.copc.laz");
    CHECK(viewer::readLink("https://a.b/rasm_viewer.html?scan=https%3A%2F%2Fa.b%2Fc.copc.laz#color=height").color == viewer::ColorMode::HEIGHT);
    CHECK(viewer::isViewerLink("https://a.b/x/rasm_viewer.html"));
    CHECK_FALSE(viewer::isViewerLink("https://a.b/c.copc.laz#view=1"));
    CHECK_FALSE(viewer::isViewerLink("rasm_viewer.html"));
}

TEST_CASE("A part of a link that makes no sense is left out, and the others count")
{
    const viewer::SharedView view = viewer::readLink("https://a.b/rasm_viewer.html#scan=https://a.b/c.laz&view=1,2,3&view=1,2,3/1,2,3&view=nan,0,0/1,1,1&box=0,0,0/1,-1,1/0&plane=1,2&measure=1,2,3&zone=61N&zone=N&zone=&color=blue&new=1&=&%&map=flat");
    CHECK(view.scan == "https://a.b/c.laz");
    CHECK_FALSE(view.hasCamera);
    CHECK_FALSE(view.cut.box);
    CHECK_FALSE(view.cut.plane);
    CHECK(view.measurements.empty());
    CHECK(view.utmZone == 0);
    CHECK(view.color == viewer::ColorMode::COUNT);
    CHECK_FALSE(view.terrain);
    CHECK(viewer::readLink("https://a.b/rasm_viewer.html").scan.empty());
}

TEST_CASE("A view far from the scan is of another one")
{
    const viewer::ScanFacts scan = makeScan(false);
    viewer::SharedView view = makeView(scan);
    CHECK(viewer::isViewOf(view, scan, false));
    view.center.x += 50000.0;
    CHECK_FALSE(viewer::isViewOf(view, scan, false));
    CHECK(viewer::isViewOf(view, scan, true)); // the map around a scan that the link names
    view.eye.x = 1e300;
    CHECK_FALSE(viewer::isViewOf(view, scan, true));
    view.hasCamera = false;
    CHECK(viewer::isViewOf(view, scan, false));
}

TEST_CASE("A link that someone wrote to do harm says little")
{
    const std::string page = "https://a.b/rasm_viewer.html#file=";
    CHECK(viewer::readLink(page + "a%0Ab%1B[31m%7Fc%00d").file == "a_b_[31m_c_d");
    CHECK(viewer::readLink(page + std::string(5000, 'x')).file.size() == 200);
    CHECK(viewer::readLink(page + std::string(viewer::MAX_LINK_LENGTH, 'x')).file.empty());
}
