// clang-format off
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace rasm
{

    // The WKT of the coordinate system that GeoTIFF keys name, which is how LAS files before 1.4 do it. records are the
    // file's (LasRecords::geoKeys). It knows UTM by its EPSG codes, Web Mercator, a Transverse Mercator or a Lambert Conformal
    // Conic projection whose numbers are in the keys, longitude and latitude, and Earth-centered coordinates. Empty for any
    // other system: the keys hold only its EPSG code, and RASM has no table of those.
    std::string             makeGeoKeyWkt(const std::vector<uint8_t>& records);

}
// clang-format on
