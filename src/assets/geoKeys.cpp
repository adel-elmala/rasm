#include "assets/geoKeys.h"
#include "assets/lasFormat.h"

#include "fmt/format.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <map>

namespace rasm
{
    namespace
    {
        constexpr uint32_t DIRECTORY_RECORD = 34735;
        constexpr uint32_t DOUBLES_RECORD = 34736;

        // The keys' ids and values are GeoTIFF's (OGC 19-008).
        constexpr uint32_t MODEL_TYPE = 1024;
        constexpr uint32_t GEOGRAPHIC_SYSTEM = 2048;
        constexpr uint32_t DATUM = 2050;
        constexpr uint32_t ANGLE_UNIT = 2054;
        constexpr uint32_t PROJECTED_SYSTEM = 3072;
        constexpr uint32_t PROJECTION = 3074;
        constexpr uint32_t METHOD = 3075;
        constexpr uint32_t LENGTH_UNIT = 3076;
        constexpr uint32_t LENGTH_UNIT_SIZE = 3077;
        constexpr uint32_t PARALLEL_1 = 3078;
        constexpr uint32_t PARALLEL_2 = 3079;
        constexpr uint32_t ORIGIN_LONGITUDE = 3080;
        constexpr uint32_t ORIGIN_LATITUDE = 3081;
        constexpr uint32_t FALSE_EASTING = 3082;
        constexpr uint32_t FALSE_NORTHING = 3083;
        constexpr uint32_t FALSE_ORIGIN_LONGITUDE = 3084;
        constexpr uint32_t FALSE_ORIGIN_LATITUDE = 3085;
        constexpr uint32_t FALSE_ORIGIN_EASTING = 3086;
        constexpr uint32_t FALSE_ORIGIN_NORTHING = 3087;
        constexpr uint32_t CENTER_LONGITUDE = 3088;
        constexpr uint32_t ORIGIN_SCALE = 3092;
        constexpr uint32_t HEIGHT_SYSTEM = 4096;
        constexpr uint32_t HEIGHT_UNIT = 4099;

        constexpr double MODEL_PROJECTED = 1.0;
        constexpr double MODEL_GEOGRAPHIC = 2.0;
        constexpr double MODEL_GEOCENTRIC = 3.0;
        constexpr double METHOD_TRANSVERSE_MERCATOR = 1.0;
        constexpr double METHOD_LAMBERT_2SP = 8.0;
        constexpr double METHOD_LAMBERT_1SP = 9.0;
        constexpr double DEGREE = 9102.0;

        struct Datum
        {
            uint32_t system; // the EPSG code of its longitudes and latitudes
            uint32_t datum;
            const char *name;
            const char *datumName;
            const char *spheroid;
            double radius;
            double inverseFlattening;
        };

        // EPSG codes that count the UTM zones up.
        struct UtmCodes
        {
            uint32_t first;
            uint32_t last;
            uint32_t zone; // the first's
            bool south;
            uint32_t system;
        };

        struct Projection
        {
            const char *method = "Transverse_Mercator";
            double latitude = 0.0;
            double longitude = 0.0;
            double scale = 1.0;
            double parallels[2] = {};
            uint32_t parallelCount = 0;
            double easting = 0.0;
            double northing = 0.0;
        };

        constexpr Datum DATUMS[] = {
            {.system = 4326, .datum = 6326, .name = "WGS 84", .datumName = "WGS_1984", .spheroid = "WGS 84", .radius = 6378137.0, .inverseFlattening = 298.257223563},
            {.system = 4269, .datum = 6269, .name = "NAD83", .datumName = "North_American_Datum_1983", .spheroid = "GRS 1980", .radius = 6378137.0, .inverseFlattening = 298.257222101},
            {.system = 4152, .datum = 6152, .name = "NAD83(HARN)", .datumName = "NAD83_High_Accuracy_Reference_Network", .spheroid = "GRS 1980", .radius = 6378137.0, .inverseFlattening = 298.257222101},
            {.system = 4759, .datum = 6759, .name = "NAD83(NSRS2007)", .datumName = "NAD83_National_Spatial_Reference_System_2007", .spheroid = "GRS 1980", .radius = 6378137.0, .inverseFlattening = 298.257222101},
            {.system = 6318, .datum = 1116, .name = "NAD83(2011)", .datumName = "NAD83_National_Spatial_Reference_System_2011", .spheroid = "GRS 1980", .radius = 6378137.0, .inverseFlattening = 298.257222101},
            {.system = 4617, .datum = 6140, .name = "NAD83(CSRS)", .datumName = "NAD83_Canadian_Spatial_Reference_System", .spheroid = "GRS 1980", .radius = 6378137.0, .inverseFlattening = 298.257222101},
            {.system = 4258, .datum = 6258, .name = "ETRS89", .datumName = "European_Terrestrial_Reference_System_1989", .spheroid = "GRS 1980", .radius = 6378137.0, .inverseFlattening = 298.257222101},
            {.system = 4674, .datum = 6674, .name = "SIRGAS 2000", .datumName = "Sistema_de_Referencia_Geocentrico_para_las_AmericaS_2000", .spheroid = "GRS 1980", .radius = 6378137.0, .inverseFlattening = 298.257222101},
            {.system = 4283, .datum = 6283, .name = "GDA94", .datumName = "Geocentric_Datum_of_Australia_1994", .spheroid = "GRS 1980", .radius = 6378137.0, .inverseFlattening = 298.257222101},
            {.system = 7844, .datum = 1168, .name = "GDA2020", .datumName = "Geocentric_Datum_of_Australia_2020", .spheroid = "GRS 1980", .radius = 6378137.0, .inverseFlattening = 298.257222101},
            {.system = 4267, .datum = 6267, .name = "NAD27", .datumName = "North_American_Datum_1927", .spheroid = "Clarke 1866", .radius = 6378206.4, .inverseFlattening = 294.978698213898},
            {.system = 4230, .datum = 6230, .name = "ED50", .datumName = "European_Datum_1950", .spheroid = "International 1924", .radius = 6378388.0, .inverseFlattening = 297.0},
        };

        constexpr UtmCodes UTM_CODES[] = {
            {.first = 32601, .last = 32660, .zone = 1, .south = false, .system = 4326},
            {.first = 32701, .last = 32760, .zone = 1, .south = true, .system = 4326},
            {.first = 26901, .last = 26923, .zone = 1, .south = false, .system = 4269},
            {.first = 3708, .last = 3726, .zone = 1, .south = false, .system = 4759},
            {.first = 3740, .last = 3749, .zone = 10, .south = false, .system = 4152},
            {.first = 6330, .last = 6348, .zone = 1, .south = false, .system = 6318},
            {.first = 2955, .last = 2957, .zone = 11, .south = false, .system = 4617},
            {.first = 2958, .last = 2962, .zone = 17, .south = false, .system = 4617},
            {.first = 3154, .last = 3157, .zone = 7, .south = false, .system = 4617},
            {.first = 3158, .last = 3160, .zone = 14, .south = false, .system = 4617},
            {.first = 25828, .last = 25838, .zone = 28, .south = false, .system = 4258},
            {.first = 31965, .last = 31976, .zone = 11, .south = false, .system = 4674},
            {.first = 31977, .last = 31985, .zone = 17, .south = true, .system = 4674},
            {.first = 28348, .last = 28358, .zone = 48, .south = true, .system = 4283},
            {.first = 7846, .last = 7859, .zone = 46, .south = true, .system = 7844},
            {.first = 26701, .last = 26722, .zone = 1, .south = false, .system = 4267},
            {.first = 23028, .last = 23038, .zone = 28, .south = false, .system = 4230},
        };
    }

    namespace
    {
        using GeoKeys = std::map<uint32_t, double>;

        // The keys with a number: the texts only describe the system.
        GeoKeys readGeoKeys(const std::vector<uint8_t> &records)
        {
            const uint8_t *directory = nullptr;
            const uint8_t *doubles = nullptr;
            size_t directoryBytes = 0;
            size_t doubleCount = 0;
            for (size_t at = 0; at + LAS_VLR_HEADER <= records.size();)
            {
                const uint32_t id = readU16(records.data() + at + 18);
                const size_t length = std::min<size_t>(readU16(records.data() + at + 20), records.size() - at - LAS_VLR_HEADER);
                const uint8_t *content = records.data() + at + LAS_VLR_HEADER;
                if (id == DIRECTORY_RECORD)
                {
                    directory = content;
                    directoryBytes = length;
                }
                if (id == DOUBLES_RECORD)
                {
                    doubles = content;
                    doubleCount = length / sizeof(double);
                }
                at += LAS_VLR_HEADER + length;
            }
            // Four numbers for the directory itself, then four a key: its id, the record its value is in, how many values, and
            // the value or its place in that record.
            GeoKeys keys;
            for (size_t at = 8; at + 8 <= directoryBytes; at += 8)
            {
                const uint32_t place = readU16(directory + at + 2);
                const uint32_t value = readU16(directory + at + 6);
                if (place == 0)
                    keys[readU16(directory + at)] = value;
                else if (place == DOUBLES_RECORD && value < doubleCount)
                    keys[readU16(directory + at)] = readF64(doubles + value * sizeof(double));
            }
            return keys;
        }

        double getKey(const GeoKeys &keys, uint32_t id, double without)
        {
            const auto found = keys.find(id);
            return found != keys.end() ? found->second : without;
        }

        // An EPSG code, or 0.
        uint32_t getCode(const GeoKeys &keys, uint32_t id)
        {
            const double value = getKey(keys, id, 0.0);
            return value >= 0.0 && value <= 65535.0 ? static_cast<uint32_t>(value) : 0;
        }

        // The first of two keys that is there: files name an origin by either.
        double getKey(const GeoKeys &keys, uint32_t id, uint32_t other, double without)
        {
            return getKey(keys, id, getKey(keys, other, without));
        }

        std::string toText(double value)
        {
            return fmt::format("{:.15g}", value); // with a point in every locale
        }

        const Datum *findDatum(double system, double datum)
        {
            const Datum *found = std::find_if(std::begin(DATUMS), std::end(DATUMS), [system, datum](const Datum &known)
                                              { return known.system == system || known.datum == datum; });
            return found != std::end(DATUMS) ? found : nullptr;
        }

        // What GEOGCS and GEOCCS both hold.
        std::string makeDatum(const Datum &datum)
        {
            return std::string("\"") + datum.name + "\",DATUM[\"" + datum.datumName + "\",SPHEROID[\"" + datum.spheroid + "\"," + toText(datum.radius) + "," + toText(datum.inverseFlattening) +
                   "]],PRIMEM[\"Greenwich\",0]";
        }

        std::string makeGeographic(const Datum &datum)
        {
            return "GEOGCS[" + makeDatum(datum) + ",UNIT[\"degree\",0.0174532925199433],AUTHORITY[\"EPSG\",\"" + std::to_string(datum.system) + "\"]]";
        }

        std::string makeUnit(double meters)
        {
            const char *name = meters == 1.0 ? "metre" : "unit";
            if (std::abs(meters - 0.3048) < 1e-9)
                name = "foot";
            else if (std::abs(meters - 1200.0 / 3937.0) < 1e-9)
                name = "US survey foot";
            return std::string("UNIT[\"") + name + "\"," + toText(meters) + "]";
        }

        std::string makeProjected(const std::string &name, const Datum &datum, const Projection &projection, double unit, uint32_t code)
        {
            std::string wkt = "PROJCS[\"" + name + "\"," + makeGeographic(datum) + ",PROJECTION[\"" + projection.method + "\"]";
            wkt += ",PARAMETER[\"latitude_of_origin\"," + toText(projection.latitude) + "],PARAMETER[\"central_meridian\"," + toText(projection.longitude) + "]";
            for (uint32_t i = 0; i < projection.parallelCount; ++i)
                wkt += ",PARAMETER[\"standard_parallel_" + std::to_string(i + 1) + "\"," + toText(projection.parallels[i]) + "]";
            if (projection.parallelCount == 0)
                wkt += ",PARAMETER[\"scale_factor\"," + toText(projection.scale) + "]";
            wkt += ",PARAMETER[\"false_easting\"," + toText(projection.easting) + "],PARAMETER[\"false_northing\"," + toText(projection.northing) + "]," + makeUnit(unit);
            wkt += ",AXIS[\"Easting\",EAST],AXIS[\"Northing\",NORTH]";
            if (code != 0)
                wkt += ",AUTHORITY[\"EPSG\",\"" + std::to_string(code) + "\"]";
            return wkt + "]";
        }

        // In the keys' own unit: some files keep a zone in feet, and then its code does not describe them.
        std::string makeUtm(const Datum &datum, uint32_t zone, bool south, double unit, uint32_t code)
        {
            if (!(unit > 0.0))
                return {};
            const Projection projection = {.longitude = 6.0 * zone - 183.0, .scale = 0.9996, .easting = 500000.0 / unit, .northing = south ? 10000000.0 / unit : 0.0};
            return makeProjected(std::string(datum.name) + " / UTM zone " + std::to_string(zone) + (south ? "S" : "N"), datum, projection, unit, unit == 1.0 ? code : 0);
        }

        // Metres in a unit of length by its EPSG code, 0 for one not known.
        double getMetres(double code)
        {
            if (code == 9001.0)
                return 1.0;
            if (code == 9002.0)
                return 0.3048;
            return code == 9003.0 ? 1200.0 / 3937.0 : 0.0;
        }

        // Metres in the keys' unit of length, 0 for one not known.
        double getUnit(const GeoKeys &keys)
        {
            const double metres = getMetres(getKey(keys, LENGTH_UNIT, 9001.0));
            return metres > 0.0 ? metres : getKey(keys, LENGTH_UNIT_SIZE, 0.0);
        }

        // Metres in the unit of the heights, 0 when the keys do not say. NAVD88's codes stand for a unit each.
        double getHeightUnit(const GeoKeys &keys)
        {
            const double metres = getMetres(getKey(keys, HEIGHT_UNIT, 0.0));
            const uint32_t system = getCode(keys, HEIGHT_SYSTEM);
            if (metres > 0.0 || (system != 5703 && system != 6360 && system != 8228))
                return metres;
            return getMetres(system == 5703 ? 9001.0 : (system == 6360 ? 9003.0 : 9002.0));
        }

        std::string makeFromParameters(const GeoKeys &keys, const Datum &datum)
        {
            const double unit = getUnit(keys);
            const double method = getKey(keys, METHOD, 0.0);
            const bool placed = keys.count(ORIGIN_LONGITUDE) + keys.count(FALSE_ORIGIN_LONGITUDE) + keys.count(CENTER_LONGITUDE) > 0;
            if (!placed || !(unit > 0.0) || getKey(keys, ANGLE_UNIT, DEGREE) != DEGREE)
                return {};
            Projection projection = {.latitude = getKey(keys, ORIGIN_LATITUDE, FALSE_ORIGIN_LATITUDE, 0.0),
                                     .longitude = getKey(keys, ORIGIN_LONGITUDE, FALSE_ORIGIN_LONGITUDE, getKey(keys, CENTER_LONGITUDE, 0.0)),
                                     .scale = getKey(keys, ORIGIN_SCALE, 1.0),
                                     .easting = getKey(keys, FALSE_EASTING, FALSE_ORIGIN_EASTING, 0.0),
                                     .northing = getKey(keys, FALSE_NORTHING, FALSE_ORIGIN_NORTHING, 0.0)};
            if (method == METHOD_LAMBERT_1SP)
                projection.method = "Lambert_Conformal_Conic_1SP";
            else if (method == METHOD_LAMBERT_2SP)
            {
                projection.method = "Lambert_Conformal_Conic_2SP";
                projection.parallels[0] = getKey(keys, PARALLEL_1, projection.latitude);
                projection.parallels[1] = getKey(keys, PARALLEL_2, projection.parallels[0]);
                projection.parallelCount = 2;
            }
            else if (method != METHOD_TRANSVERSE_MERCATOR)
                return {};
            return makeProjected(std::string(datum.name) + " / unnamed", datum, projection, unit, 0);
        }

        // The system of x and y, or of all three for an Earth-centered one.
        std::string makeSystem(const GeoKeys &keys)
        {
            const double model = getKey(keys, MODEL_TYPE, 0.0);
            const Datum *datum = findDatum(getKey(keys, GEOGRAPHIC_SYSTEM, 0.0), getKey(keys, DATUM, 0.0));
            if (model == MODEL_GEOGRAPHIC && datum != nullptr)
                return makeGeographic(*datum);
            if (model == MODEL_GEOCENTRIC && datum != nullptr)
                return "GEOCCS[" + makeDatum(*datum) + ",UNIT[\"metre\",1],AXIS[\"Geocentric X\",OTHER],AXIS[\"Geocentric Y\",OTHER],AXIS[\"Geocentric Z\",NORTH]]";
            if (model != MODEL_PROJECTED)
                return {};

            const uint32_t code = getCode(keys, PROJECTED_SYSTEM);
            for (const UtmCodes &codes : UTM_CODES)
            {
                if (code >= codes.first && code <= codes.last)
                    return makeUtm(*findDatum(codes.system, 0.0), codes.zone + code - codes.first, codes.south, getUnit(keys), code);
            }
            if (code == 3857)
                return makeProjected("WGS 84 / Pseudo-Mercator", DATUMS[0], {.method = "Mercator_Auxiliary_Sphere"}, 1.0, code);
            if (datum == nullptr)
                return {};
            // UTM without a system's code of its own: 16001 to 16060 in the north, 16101 to 16160 in the south.
            const uint32_t projection = getCode(keys, PROJECTION);
            const uint32_t zone = projection % 100;
            if ((projection / 100 == 160 || projection / 100 == 161) && zone >= 1 && zone <= 60)
                return makeUtm(*datum, zone, projection / 100 == 161, getUnit(keys), 0);
            return makeFromParameters(keys, *datum);
        }
    }

    std::string makeGeoKeyWkt(const std::vector<uint8_t> &records)
    {
        const GeoKeys keys = readGeoKeys(records);
        const bool finite = std::all_of(keys.begin(), keys.end(), [](const GeoKeys::value_type &key)
                                        { return std::isfinite(key.second); });
        if (!finite)
            return {};
        const std::string system = makeSystem(keys);
        const double heightUnit = getHeightUnit(keys);
        if (system.rfind("PROJCS[\"", 0) != 0 || heightUnit == 0.0)
            return system;
        const size_t nameStart = std::strlen("PROJCS[\"");
        const std::string name = system.substr(nameStart, system.find('"', nameStart) - nameStart);
        return "COMPD_CS[\"" + name + " + height\"," + system + ",VERT_CS[\"height\",VERT_DATUM[\"unnamed\",2005]," + makeUnit(heightUnit) + ",AXIS[\"Up\",UP]]]";
    }
}
