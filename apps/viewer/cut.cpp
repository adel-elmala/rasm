#include "cut.h"

#include "glm/gtc/quaternion.hpp"

#include <algorithm>
#include <cmath>

namespace viewer
{
    namespace
    {
        // Turned clockwise seen from above, as a compass counts.
        ScanAxes turnAxes(const ScanAxes &axes, float degrees)
        {
            const double angle = glm::radians(static_cast<double>(degrees));
            return {.east = std::cos(angle) * axes.east - std::sin(angle) * axes.north,
                    .north = std::sin(angle) * axes.east + std::cos(angle) * axes.north,
                    .up = axes.up};
        }
    }

    Cut makeCut(const ScanFacts &scan)
    {
        const ScanAxes axes = getScanAxes(scan);
        glm::dvec2 low(0.0);
        glm::dvec2 high(0.0);
        for (const glm::vec3 &point : scan.ground)
        {
            if (std::isnan(point.x))
                continue;
            const glm::dvec2 offset(glm::dot(glm::dvec3(point), axes.east), glm::dot(glm::dvec3(point), axes.north));
            low = glm::min(low, offset);
            high = glm::max(high, offset);
        }
        if (low == high)
        {
            low = glm::dvec2(-0.5 * scan.viewRadius);
            high = glm::dvec2(0.5 * scan.viewRadius);
        }
        // All of the height, and some more: the range leaves out the outermost points.
        const double middle = getHeight(scan, scan.viewCenter);
        const double margin = 0.05 * scan.viewRadius;
        const double bottom = static_cast<double>(scan.heights.min) - middle - margin;
        const double top = static_cast<double>(scan.heights.max) - middle + margin;
        Cut cut;
        cut.boxCenter = glm::dvec3(0.5 * (low + high), 0.5 * (bottom + top));
        cut.boxHalfSize = glm::dvec3(glm::max(0.25 * (high - low), glm::dvec2(margin)), 0.5 * (top - bottom));
        return cut;
    }

    ScanAxes getScanAxes(const ScanFacts &scan)
    {
        return {.east = glm::cross(scan.north, scan.up), .north = scan.north, .up = scan.up};
    }

    ScanAxes getBoxAxes(const Cut &cut, const ScanAxes &scan)
    {
        return turnAxes(scan, cut.boxTurn);
    }

    glm::dvec3 getBoxCenter(const Cut &cut, const ScanFacts &scan)
    {
        const ScanAxes axes = getScanAxes(scan);
        return scan.viewCenter + cut.boxCenter.x * axes.east + cut.boxCenter.y * axes.north + cut.boxCenter.z * axes.up;
    }

    glm::dvec3 getPlaneNormal(const Cut &cut, const ScanAxes &scan)
    {
        const double tilt = glm::radians(static_cast<double>(cut.planeTilt));
        const glm::dvec3 normal = std::cos(tilt) * turnAxes(scan, cut.planeTurn).north - std::sin(tilt) * scan.up;
        return cut.planeFlipped ? -normal : normal;
    }

    glm::dvec3 getPlaneCenter(const Cut &cut, const ScanFacts &scan)
    {
        return scan.viewCenter + cut.planeOffset * getPlaneNormal(cut, getScanAxes(scan));
    }

    void moveBoxSide(Cut &cut, int axis, double side, double distance, double smallest)
    {
        const double halfSize = std::max(cut.boxHalfSize[axis] + 0.5 * distance, 0.5 * smallest);
        const double moved = side * (halfSize - cut.boxHalfSize[axis]);
        cut.boxHalfSize[axis] = halfSize;
        // The center is along the scan's axes, the side along the box's.
        const ScanAxes axes = getBoxAxes(cut, ScanAxes());
        cut.boxCenter += moved * (axis == 0 ? axes.east : axis == 1 ? axes.north
                                                                    : axes.up);
    }

    rasm::ClipPlanes getClipPlanes(const Cut &cut, const ScanFacts &scan)
    {
        rasm::ClipPlanes planes;
        if (cut.box)
        {
            const ScanAxes axes = getBoxAxes(cut, getScanAxes(scan));
            planes = rasm::makeClipBox(getBoxCenter(cut, scan), cut.boxHalfSize, glm::quat(glm::quat_cast(glm::dmat3(axes.east, axes.north, axes.up))));
        }
        if (cut.plane)
            planes.planes[planes.count++] = {.point = getPlaneCenter(cut, scan), .normal = glm::vec3(getPlaneNormal(cut, getScanAxes(scan)))};
        return planes;
    }

    bool isCutAway(const rasm::ClipPlanes &planes, const glm::dvec3 &center, double radius)
    {
        for (uint32_t i = 0; i < planes.count; ++i)
        {
            if (glm::dot(glm::normalize(glm::dvec3(planes.planes[i].normal)), center - planes.planes[i].point) < -radius)
                return true;
        }
        return false;
    }
}
