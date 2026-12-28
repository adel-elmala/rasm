// clang-format off
#pragma once

#include "coordinateSystem.h"

#include "glm/glm.hpp"

#include <string>
#include <vector>

namespace viewer
{

    // What the user measures between points of the scan, in the file's coordinates: a distance between two points, or the
    // area inside three or more.
    struct Measurement
    {
        std::vector<glm::dvec3>             points;
        bool                                area            = false;
    };

    // In the unit of the file's x and y, height too. A file whose heights have another unit is converted.
    struct DistanceValues
    {
        double                              straight        = 0.0;
        double                              horizontal      = 0.0;
        double                              height          = 0.0;              // of the second point over the first
    };

    struct AreaValues
    {
        double                              fromAbove       = 0.0;              // as on a map: a piece of land's
        double                              sloped          = 0.0;              // on the plane that fits the corners: a roof's, a wall's
        double                              outline         = 0.0;              // the length around it
        bool                                crossed         = false;            // the outline crosses itself: neither area is right
    };

    // The points from their middle: east, north and up, in the unit of the file's x and y. Lengths are those of the file's
    // own projection, as in a survey. Only Web Mercator's are corrected, whose metres are far too long away from the equator.
    std::vector<glm::dvec3>                 getOffsets(const CoordinateSystem& system, const std::vector<glm::dvec3>& points);

    DistanceValues                          measureDistance(const CoordinateSystem& system, const glm::dvec3& from, const glm::dvec3& to);
    // Of three corners or more, in their order around it.
    AreaValues                              measureArea(const CoordinateSystem& system, const std::vector<glm::dvec3>& corners);

    // "1,234,567.8"
    std::string                             formatNumber(double value, int decimals);
    // "1,234.56 m", or without a unit when the file does not name it.
    std::string                             formatLength(double length, const char* unit);
    std::string                             formatArea(double area, const char* unit);

    // "x,y,z/x,y,z": two points are a distance, more an area. False for any other text.
    bool                                    parseMeasurement(const std::string& text, Measurement& measurement);

}
// clang-format on
