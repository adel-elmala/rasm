// clang-format off
#pragma once

#include "glm/glm.hpp"

#include <cstdint>
#include <string>

namespace viewer
{

    enum class Projection : uint32_t
    {
        NONE,                                                               // no system, or one the viewer does not convert
        DEGREES,                                                            // longitude and latitude: not converted either
        GEOCENTRIC,
        WEB_MERCATOR,
        TRANSVERSE_MERCATOR,                                                // UTM is one
        LAMBERT_CONIC,                                                      // Lambert Conformal Conic
    };

    // A file's coordinate system, as the numbers that take its positions to the map's longitude and latitude (WGS 84) and
    // back. The projections' formulas and their constants are those of the EPSG's Guidance Note 7-2.
    struct CoordinateSystem
    {
        Projection                          projection      = Projection::NONE;
        bool                                rough           = false;        // a datum whose offset from WGS 84 is not known: up to some hundred metres off
        double                              unit            = 1.0;          // metres in one of the file's x and y
        double                              heightUnit      = 1.0;          // metres in one of the heights that toEarth gives
        double                              radius          = 6378137.0;    // the ellipsoid's, at the equator
        double                              flattening      = 1.0 / 298.257223563;
        double                              meridian        = 0.0;          // the central one, in radians from Greenwich
        double                              falseEasting    = 0.0;          // in metres
        double                              falseNorthing   = 0.0;          // of the equator, of the cone's tip for LAMBERT_CONIC
        double                              scale           = 1.0;          // the metres that the projection's own unit is
        double                              cone            = 1.0;          // the part of a full turn that the cone unrolls to
        glm::dvec3                          datumOffset     = glm::dvec3(0.0);  // from this datum to WGS 84, Earth-centered: moved, turned, scaled
        glm::dvec3                          datumRotation   = glm::dvec3(0.0);  // in radians
        double                              datumScale      = 0.0;
    };

    // From an OGC WKT, 1 or 2. A text that names several systems, such as one with a height system, gives the first.
    CoordinateSystem                        parseCoordinateSystem(const std::string& wkt);
    // On WGS 84, in metres. zone is 1 to 60.
    CoordinateSystem                        makeUtmSystem(uint32_t zone, bool south);

    bool                                    isConverted(const CoordinateSystem& system);
    // "m" or "ft" for a unit of this many metres, empty for another.
    const char*                             getUnitName(double unit);
    // Longitude and latitude in radians, and the height: over the ellipsoid in metres for GEOCENTRIC, else z as it is, in heightUnit.
    glm::dvec3                              toEarth(const CoordinateSystem& system, const glm::dvec3& position);
    glm::dvec3                              fromEarth(const CoordinateSystem& system, const glm::dvec3& earth);
    // There and back it is the same position: it lies where the projection is good.
    bool                                    isOnEarth(const CoordinateSystem& system, const glm::dvec3& position);

}
// clang-format on
