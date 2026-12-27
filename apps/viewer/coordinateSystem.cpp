#include "coordinateSystem.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <initializer_list>
#include <iterator>
#include <numbers>
#include <utility>
#include <vector>

namespace viewer
{
    namespace
    {
        constexpr double PI = std::numbers::pi;
        constexpr double DEGREE = PI / 180.0;
        constexpr double ARC_SECOND = DEGREE / 3600.0;
        constexpr int MAX_DEPTH = 32;
        // Real ones have a few thousand letters, and each bracket of a hostile one takes memory.
        constexpr size_t MAX_TEXT = 1u << 20;

        // KEYWORD[value, "text", CHILD[...], ...]. The names are in capitals, without spaces or signs: programs write
        // False_Easting and "False easting".
        struct WktNode
        {
            std::string name;
            std::vector<std::string> values;
            std::vector<WktNode> children;
        };

        // A datum far from WGS 84, which most files name without a TOWGS84: the offset for the whole country, right to about
        // ten metres.
        struct OldDatum
        {
            const char *name;     // a part of it
            double parameters[7]; // metres, arc seconds, parts in a million, as TOWGS84 has them
        };

        constexpr OldDatum OLD_DATUMS[] = {
            {.name = "NORTHAMERICANDATUM1927", .parameters = {-8.0, 160.0, 176.0}},
            {.name = "NORTHAMERICAN1927", .parameters = {-8.0, 160.0, 176.0}},
            {.name = "EUROPEANDATUM1950", .parameters = {-87.0, -98.0, -121.0}},
            {.name = "EUROPEAN1950", .parameters = {-87.0, -98.0, -121.0}},
            {.name = "ORDNANCESURVEYOFGREATBRITAIN1936", .parameters = {446.448, -125.157, 542.06, 0.15, 0.247, 0.842, -20.489}},
            {.name = "OSGB1936", .parameters = {446.448, -125.157, 542.06, 0.15, 0.247, 0.842, -20.489}},
            {.name = "DEUTSCHESHAUPTDREIECKSNETZ", .parameters = {598.1, 73.7, 418.2, 0.202, 0.045, -2.455, 6.7}},
            {.name = "NOUVELLETRIANGULATIONFRANCAISE", .parameters = {-168.0, -60.0, 320.0}},
            {.name = "GREEKGEODETICREFERENCESYSTEM1987", .parameters = {-199.87, 74.79, 246.62}},
            {.name = "GGRS1987", .parameters = {-199.87, 74.79, 246.62}},
            {.name = "VIETNAM2000", .parameters = {-191.90441429, -39.30318279, -111.45032835, 0.00928836, -0.01975479, 0.00427372, 0.252906278}},
            {.name = "ISRAEL", .parameters = {23.772, 17.49, 17.859, -0.3132, -1.85274, 1.67299, -5.4262}},
            {.name = "IG05", .parameters = {23.772, 17.49, 17.859, -0.3132, -1.85274, 1.67299, -5.4262}},
            {.name = "KUWAITUTILITY", .parameters = {226.702, -193.337, -35.371, -2.229, -4.391, 9.238, 0.9798}},
        };
    }

    namespace
    {
        std::string normalize(const std::string &text)
        {
            std::string name;
            for (const char c : text)
            {
                if (std::isalnum(static_cast<unsigned char>(c)) != 0)
                    name.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
            }
            return name;
        }

        // The node that starts at `at`, which ends up behind it. A text cut short gives what is there.
        WktNode parseNode(const std::string &text, size_t &at, int depth)
        {
            WktNode node;
            const size_t open = std::min(text.find_first_of("[(", at), text.size());
            node.name = normalize(text.substr(at, open - at));
            at = open + 1;
            while (at < text.size())
            {
                const char c = text[at];
                if (c == ']' || c == ')')
                {
                    ++at;
                    break;
                }
                if (c == ',' || std::isspace(static_cast<unsigned char>(c)) != 0)
                {
                    ++at;
                }
                else if (c == '"')
                {
                    const size_t end = std::min(text.find('"', at + 1), text.size());
                    node.values.push_back(text.substr(at + 1, end - at - 1));
                    at = end + 1;
                }
                else
                {
                    const size_t end = std::min(text.find_first_of("[](),\"", at), text.size());
                    if (end < text.size() && (text[end] == '[' || text[end] == '('))
                    {
                        if (depth == MAX_DEPTH) // no real one is this deep
                            at = text.size();
                        else
                            node.children.push_back(parseNode(text, at, depth + 1));
                        continue;
                    }
                    node.values.push_back(text.substr(at, end - at));
                    // A text that follows without a comma is a value of its own.
                    at = end;
                }
            }
            return node;
        }

        bool isOneOf(const std::string &name, std::initializer_list<const char *> names)
        {
            return std::any_of(names.begin(), names.end(), [&name](const char *other)
                               { return name == other; });
        }

        // The first in the text's order, the node itself included.
        const WktNode *find(const WktNode &node, std::initializer_list<const char *> names)
        {
            if (isOneOf(node.name, names))
                return &node;
            for (const WktNode &child : node.children)
            {
                if (const WktNode *found = find(child, names))
                    return found;
            }
            return nullptr;
        }

        const WktNode *findChild(const WktNode &node, std::initializer_list<const char *> names)
        {
            const auto found = std::find_if(node.children.begin(), node.children.end(), [names](const WktNode &child)
                                            { return isOneOf(child.name, names); });
            return found != node.children.end() ? &*found : nullptr;
        }

        // Not a number when it is none.
        double getNumber(const WktNode &node, size_t index)
        {
            if (index >= node.values.size())
                return std::nan("");
            const char *text = node.values[index].c_str();
            char *end = nullptr;
            const double number = std::strtod(text, &end);
            return end != text ? number : std::nan("");
        }

        std::string getText(const WktNode *node)
        {
            return node != nullptr && !node->values.empty() ? normalize(node->values[0]) : std::string();
        }

        // Metres or radians in the unit that a node names, or `without`.
        double getUnit(const WktNode &node, double without)
        {
            const WktNode *unit = findChild(node, {"UNIT", "LENGTHUNIT", "ANGLEUNIT"});
            const double size = unit != nullptr ? getNumber(*unit, 1) : without;
            // Files round a degree up, and 90 of those lie beyond the pole.
            return std::abs(size - DEGREE) < 1e-12 ? DEGREE : size;
        }

        // The parameter of any of these names, in metres or radians, or `without` in them.
        double getParameter(const WktNode &conversion, std::initializer_list<const char *> names, double unit, double without)
        {
            for (const WktNode &child : conversion.children)
            {
                if (child.name == "PARAMETER" && isOneOf(getText(&child), names))
                    return getNumber(child, 1) * getUnit(child, unit);
            }
            return without;
        }

        double getEccentricity(const CoordinateSystem &system)
        {
            return std::sqrt(system.flattening * (2.0 - system.flattening));
        }

        // Mercator's northing of a latitude for a globe of radius 1. It keeps the shapes, so it is what the other projections
        // start from.
        double getMercator(double latitude, double eccentricity)
        {
            return std::asinh(std::tan(latitude)) - eccentricity * std::atanh(eccentricity * std::sin(latitude));
        }

        double getLatitude(double mercator, double eccentricity)
        {
            double latitude = std::atan(std::sinh(mercator));
            // Each step leaves less than a hundredth of the error.
            for (int i = 0; i < 8; ++i)
                latitude = std::atan(std::sinh(mercator + eccentricity * std::atanh(eccentricity * std::sin(latitude))));
            return latitude;
        }

        // The distance to the equator along a meridian is the angle on a sphere of this radius, after a few waves.
        double getMeridianRadius(const CoordinateSystem &system)
        {
            const double n = system.flattening / (2.0 - system.flattening);
            return system.radius / (1.0 + n) * (1.0 + n * n / 4.0 + n * n * n * n / 64.0);
        }

        // Krueger's series, x along the central meridian and y to the east, both angles: exact to a micrometre over a UTM zone.
        glm::dvec2 projectTransverse(const CoordinateSystem &system, double latitude, double longitude)
        {
            const double n = system.flattening / (2.0 - system.flattening);
            const double waves[4] = {n / 2.0 - 2.0 * n * n / 3.0 + 5.0 * n * n * n / 16.0 + 41.0 * n * n * n * n / 180.0,
                                     13.0 * n * n / 48.0 - 3.0 * n * n * n / 5.0 + 557.0 * n * n * n * n / 1440.0,
                                     61.0 * n * n * n / 240.0 - 103.0 * n * n * n * n / 140.0,
                                     49561.0 * n * n * n * n / 161280.0};
            const double slope = std::sinh(getMercator(latitude, getEccentricity(system)));
            const glm::dvec2 sphere(std::atan2(slope, std::cos(longitude)), std::asinh(std::sin(longitude) / std::hypot(slope, std::cos(longitude))));
            glm::dvec2 angles = sphere;
            for (int i = 0; i < 4; ++i)
            {
                const double turns = 2.0 * (i + 1);
                angles += waves[i] * glm::dvec2(std::sin(turns * sphere.x) * std::cosh(turns * sphere.y), std::cos(turns * sphere.x) * std::sinh(turns * sphere.y));
            }
            return angles;
        }

        // Back from it: longitude and latitude.
        glm::dvec2 unprojectTransverse(const CoordinateSystem &system, const glm::dvec2 &angles)
        {
            const double n = system.flattening / (2.0 - system.flattening);
            const double waves[4] = {n / 2.0 - 2.0 * n * n / 3.0 + 37.0 * n * n * n / 96.0 - n * n * n * n / 360.0,
                                     n * n / 48.0 + n * n * n / 15.0 - 437.0 * n * n * n * n / 1440.0,
                                     17.0 * n * n * n / 480.0 - 37.0 * n * n * n * n / 840.0,
                                     4397.0 * n * n * n * n / 161280.0};
            glm::dvec2 sphere = angles;
            for (int i = 0; i < 4; ++i)
            {
                const double turns = 2.0 * (i + 1);
                sphere -= waves[i] * glm::dvec2(std::sin(turns * angles.x) * std::cosh(turns * angles.y), std::cos(turns * angles.x) * std::sinh(turns * angles.y));
            }
            const double slope = std::sin(sphere.x) / std::hypot(std::sinh(sphere.y), std::cos(sphere.x));
            return {std::atan2(std::sinh(sphere.y), std::cos(sphere.x)), getLatitude(std::asinh(slope), getEccentricity(system))};
        }

        glm::dvec3 toGeocentric(const glm::dvec3 &earth, double radius, double flattening)
        {
            const double squared = flattening * (2.0 - flattening);
            const double sine = std::sin(earth.y);
            const double normal = radius / std::sqrt(1.0 - squared * sine * sine);
            const double across = (normal + earth.z) * std::cos(earth.y);
            return {across * std::cos(earth.x), across * std::sin(earth.x), (normal * (1.0 - squared) + earth.z) * sine};
        }

        glm::dvec3 fromGeocentric(const glm::dvec3 &position, double radius, double flattening)
        {
            const double squared = flattening * (2.0 - flattening);
            const double across = std::hypot(position.x, position.y);
            double latitude = std::atan2(position.z, across * (1.0 - squared));
            double normal = radius;
            for (int i = 0; i < 8; ++i)
            {
                const double sine = std::sin(latitude);
                normal = radius / std::sqrt(1.0 - squared * sine * sine);
                latitude = std::atan2(position.z + squared * normal * sine, across);
            }
            const double sine = std::sin(latitude);
            // Along the normal, so it is good at the poles too.
            const double height = across * std::cos(latitude) + position.z * sine - radius * std::sqrt(1.0 - squared * sine * sine);
            return {std::atan2(position.y, position.x), latitude, height};
        }

        bool hasDatumChange(const CoordinateSystem &system)
        {
            return system.datumOffset != glm::dvec3(0.0) || system.datumRotation != glm::dvec3(0.0) || system.datumScale != 0.0;
        }

        // Earth-centered, from the file's datum to WGS 84.
        glm::dvec3 leaveDatum(const CoordinateSystem &system, const glm::dvec3 &position)
        {
            return position + system.datumOffset + glm::cross(system.datumRotation, position) + system.datumScale * position;
        }

        glm::dvec3 enterDatum(const CoordinateSystem &system, const glm::dvec3 &position)
        {
            // Turning and scaling change so little that each step leaves less than a thousandth of the error.
            glm::dvec3 own = position;
            for (int i = 0; i < 5; ++i)
                own = position - system.datumOffset - glm::cross(system.datumRotation, own) - system.datumScale * own;
            return own;
        }

        void setDatum(CoordinateSystem &system, const double *parameters)
        {
            system.datumOffset = glm::dvec3(parameters[0], parameters[1], parameters[2]);
            system.datumRotation = ARC_SECOND * glm::dvec3(parameters[3], parameters[4], parameters[5]);
            system.datumScale = 1e-6 * parameters[6];
        }

        void readDatum(const WktNode &root, CoordinateSystem &system)
        {
            const WktNode *ellipsoid = find(root, {"SPHEROID", "ELLIPSOID"});
            if (ellipsoid == nullptr)
                return;
            system.radius = getNumber(*ellipsoid, 1) * getUnit(*ellipsoid, 1.0);
            const double inverse = getNumber(*ellipsoid, 2);
            system.flattening = inverse == 0.0 ? 0.0 : 1.0 / inverse; // 0 stands for a sphere
            const std::string datum = getText(find(root, {"DATUM", "GEODETICDATUM", "TRF", "ENSEMBLE"}));
            if (const WktNode *shift = find(root, {"TOWGS84"}))
            {
                double parameters[7] = {};
                for (size_t i = 0; i < std::min<size_t>(shift->values.size(), 7); ++i)
                    parameters[i] = getNumber(*shift, i);
                setDatum(system, parameters);
                return;
            }
            const OldDatum *old = std::find_if(std::begin(OLD_DATUMS), std::end(OLD_DATUMS), [&datum](const OldDatum &known)
                                               { return datum.find(known.name) != std::string::npos; });
            if (old != std::end(OLD_DATUMS))
                setDatum(system, old->parameters);
            else // the others with this radius lie within six metres of WGS 84
                system.rough = system.radius != 6378137.0;
        }

        // The rest of a TRANSVERSE_MERCATOR, whose falseNorthing is still that of the origin's latitude.
        void finishTransverse(CoordinateSystem &system, double latitude, double factor)
        {
            system.projection = Projection::TRANSVERSE_MERCATOR;
            system.scale = factor * getMeridianRadius(system);
            system.falseNorthing -= system.scale * projectTransverse(system, latitude, 0.0).x;
        }

        // The same of a LAMBERT_CONIC. One standard parallel is the two at the same latitude.
        void finishLambert(CoordinateSystem &system, double latitude, double factor, double parallel1, double parallel2)
        {
            const double eccentricity = getEccentricity(system);
            const double sine1 = eccentricity * std::sin(parallel1);
            const double sine2 = eccentricity * std::sin(parallel2);
            const double width1 = std::cos(parallel1) / std::sqrt(1.0 - sine1 * sine1);
            const double width2 = std::cos(parallel2) / std::sqrt(1.0 - sine2 * sine2);
            const double north1 = getMercator(parallel1, eccentricity);
            const double north2 = getMercator(parallel2, eccentricity);
            system.cone = std::abs(parallel1 - parallel2) < 1e-9 ? std::sin(parallel1) : (std::log(width1) - std::log(width2)) / (north2 - north1);
            system.scale = factor * system.radius * width1 * std::exp(system.cone * north1) / system.cone;
            system.falseNorthing += system.scale * std::exp(-system.cone * getMercator(latitude, eccentricity));
            system.projection = Projection::LAMBERT_CONIC;
        }

        void readProjected(const WktNode &root, CoordinateSystem &system)
        {
            // WKT 1 has the method and the parameters in the system itself, WKT 2 in a node of their own.
            const WktNode *inner = findChild(root, {"CONVERSION", "DERIVINGCONVERSION"});
            const WktNode &conversion = inner != nullptr ? *inner : root;
            const std::string method = getText(findChild(conversion, {"METHOD", "PROJECTION"}));
            const WktNode *base = findChild(root, {"GEOGCS", "BASEGEOGCRS", "BASEGEODCRS"});
            const WktNode *axis = findChild(root, {"AXIS"});
            const double angle = base != nullptr ? getUnit(*base, DEGREE) : DEGREE;
            system.unit = getUnit(root, axis != nullptr ? getUnit(*axis, 1.0) : 1.0);
            const double latitude = getParameter(conversion, {"LATITUDEOFORIGIN", "LATITUDEOFNATURALORIGIN", "LATITUDEOFFALSEORIGIN"}, angle, 0.0);
            const double factor = getParameter(conversion, {"SCALEFACTOR", "SCALEFACTORATNATURALORIGIN"}, 1.0, 1.0);
            system.meridian = getParameter(conversion, {"CENTRALMERIDIAN", "LONGITUDEOFORIGIN", "LONGITUDEOFNATURALORIGIN", "LONGITUDEOFFALSEORIGIN"}, angle, 0.0);
            system.falseEasting = getParameter(conversion, {"FALSEEASTING", "EASTINGATFALSEORIGIN"}, system.unit, 0.0);
            system.falseNorthing = getParameter(conversion, {"FALSENORTHING", "NORTHINGATFALSEORIGIN"}, system.unit, 0.0);
            if (const WktNode *prime = find(root, {"PRIMEM", "PRIMEMERIDIAN"})) // in degrees in WKT 1, also with grads elsewhere
                system.meridian += getNumber(*prime, 1) * getUnit(*prime, DEGREE);

            if (isOneOf(method, {"TRANSVERSEMERCATOR", "GAUSSKRUGER"}))
                finishTransverse(system, latitude, factor);
            else if (isOneOf(method, {"LAMBERTCONFORMALCONIC", "LAMBERTCONFORMALCONIC1SP", "LAMBERTCONFORMALCONIC2SP", "LAMBERTCONICCONFORMAL1SP", "LAMBERTCONICCONFORMAL2SP"}))
            {
                const double parallel1 = getParameter(conversion, {"STANDARDPARALLEL1", "LATITUDEOF1STSTANDARDPARALLEL"}, angle, latitude);
                const double parallel2 = getParameter(conversion, {"STANDARDPARALLEL2", "LATITUDEOF2NDSTANDARDPARALLEL"}, angle, parallel1);
                finishLambert(system, latitude, factor, parallel1, parallel2);
            }
            else
            {
                // GDAL's WKT 1 calls it a Mercator, and says that it is on a sphere in an extension.
                const WktNode *extension = findChild(root, {"EXTENSION"});
                const bool onSphere = extension != nullptr && extension->values.size() > 1 && extension->values[1].find("+b=6378137") != std::string::npos;
                if (!isOneOf(method, {"MERCATORAUXILIARYSPHERE", "POPULARVISUALISATIONPSEUDOMERCATOR"}) && !(method == "MERCATOR1SP" && onSphere))
                    return;
                system.projection = Projection::WEB_MERCATOR;
                system.flattening = 0.0;
                system.scale = system.radius;
            }
        }
    }

    CoordinateSystem parseCoordinateSystem(const std::string &wkt)
    {
        CoordinateSystem system;
        if (wkt.size() > MAX_TEXT)
            return system;
        size_t at = 0;
        const WktNode text = parseNode(wkt, at, 0);
        const WktNode *root = find(text, {"PROJCS", "PROJCRS", "PROJECTEDCRS", "GEOCCS", "GEODCRS", "GEODETICCRS", "GEOGCS", "GEOGCRS", "GEOGRAPHICCRS"});
        if (root == nullptr)
            return system;
        readDatum(*root, system);
        const WktNode *axes = findChild(*root, {"CS"});
        if (isOneOf(root->name, {"PROJCS", "PROJCRS", "PROJECTEDCRS"}))
            readProjected(*root, system);
        else if (root->name == "GEOCCS" || getText(axes) == "CARTESIAN")
        {
            system.projection = Projection::GEOCENTRIC;
            const WktNode *axis = findChild(*root, {"AXIS"});
            system.unit = getUnit(*root, axis != nullptr ? getUnit(*axis, 1.0) : 1.0);
        }
        else
            system.projection = Projection::DEGREES;
        // A file without a height system has its heights in the unit of its x and y, as a rule.
        const WktNode *vertical = find(text, {"VERT_CS", "VERTCS", "VERTCRS", "VERTICALCRS"});
        const WktNode *upAxis = vertical != nullptr ? findChild(*vertical, {"AXIS"}) : nullptr;
        if (vertical != nullptr)
            system.heightUnit = getUnit(*vertical, upAxis != nullptr ? getUnit(*upAxis, 1.0) : 1.0);
        else if (system.projection != Projection::GEOCENTRIC)
            system.heightUnit = system.unit;
        if (system.projection == Projection::GEOCENTRIC || !(system.heightUnit > 0.01 && system.heightUnit < 100.0))
            system.heightUnit = 1.0;
        const double all = system.unit + system.radius + system.flattening + system.meridian + system.falseEasting + system.falseNorthing + system.scale + system.cone +
                           glm::dot(system.datumOffset + system.datumRotation, glm::dvec3(1.0)) + system.datumScale;
        const bool possible = std::isfinite(all) && system.unit > 0.0 && system.radius > 0.0 && system.flattening >= 0.0 && system.flattening < 0.1 && system.scale != 0.0;
        if (possible || system.projection == Projection::DEGREES)
            return system;
        // What is Earth-centered stands upright also with a broken ellipsoid.
        return {.projection = system.projection == Projection::GEOCENTRIC ? Projection::GEOCENTRIC : Projection::NONE};
    }

    CoordinateSystem makeUtmSystem(uint32_t zone, bool south)
    {
        CoordinateSystem system;
        system.meridian = DEGREE * (6.0 * zone - 183.0);
        system.falseEasting = 500000.0;
        system.falseNorthing = south ? 10000000.0 : 0.0;
        finishTransverse(system, 0.0, 0.9996);
        return system;
    }

    bool isConverted(const CoordinateSystem &system)
    {
        return system.projection != Projection::NONE && system.projection != Projection::DEGREES;
    }

    const char *getUnitName(double unit)
    {
        if (std::abs(unit - 1.0) < 1e-9)
            return "m";
        return std::abs(unit - 0.3048) < 1e-5 ? "ft" : "";
    }

    glm::dvec3 toEarth(const CoordinateSystem &system, const glm::dvec3 &position)
    {
        const double east = position.x * system.unit - system.falseEasting;
        const double north = position.y * system.unit - system.falseNorthing;
        glm::dvec3 earth(0.0, 0.0, position.z);
        if (system.projection == Projection::GEOCENTRIC)
            return fromGeocentric(leaveDatum(system, system.unit * position), CoordinateSystem().radius, CoordinateSystem().flattening);
        if (system.projection == Projection::WEB_MERCATOR)
        {
            // Its longitudes and latitudes are WGS 84's, only its formula is a sphere's.
            return {std::remainder(system.meridian + east / system.scale, 2.0 * PI), std::atan(std::sinh(north / system.scale)), position.z};
        }
        if (system.projection == Projection::TRANSVERSE_MERCATOR)
        {
            const glm::dvec2 place = unprojectTransverse(system, glm::dvec2(north, east) / system.scale);
            earth.x = place.x;
            earth.y = place.y;
        }
        else if (system.projection == Projection::LAMBERT_CONIC)
        {
            // From the cone's tip, which is in the south for a cone below the equator.
            const double sign = system.cone > 0.0 ? 1.0 : -1.0;
            earth.x = std::atan2(sign * east, -sign * north) / system.cone;
            earth.y = getLatitude(-std::log(std::hypot(east, north) / std::abs(system.scale)) / system.cone, getEccentricity(system));
        }
        earth.x += system.meridian;
        if (hasDatumChange(system))
        {
            const glm::dvec3 moved = leaveDatum(system, toGeocentric(glm::dvec3(earth.x, earth.y, 0.0), system.radius, system.flattening));
            earth = fromGeocentric(moved, CoordinateSystem().radius, CoordinateSystem().flattening);
            earth.z = position.z;
        }
        earth.x = std::remainder(earth.x, 2.0 * PI);
        return earth;
    }

    glm::dvec3 fromEarth(const CoordinateSystem &system, const glm::dvec3 &earth)
    {
        glm::dvec3 own = earth;
        if (system.projection == Projection::GEOCENTRIC)
            return enterDatum(system, toGeocentric(earth, CoordinateSystem().radius, CoordinateSystem().flattening)) / system.unit;
        if (hasDatumChange(system))
            own = fromGeocentric(enterDatum(system, toGeocentric(glm::dvec3(earth.x, earth.y, 0.0), CoordinateSystem().radius, CoordinateSystem().flattening)), system.radius, system.flattening);
        const double longitude = std::remainder(own.x - system.meridian, 2.0 * PI);
        glm::dvec2 plane(0.0);
        if (system.projection == Projection::WEB_MERCATOR)
            plane = system.scale * glm::dvec2(longitude, std::asinh(std::tan(own.y)));
        else if (system.projection == Projection::TRANSVERSE_MERCATOR)
        {
            const glm::dvec2 angles = projectTransverse(system, own.y, longitude);
            plane = system.scale * glm::dvec2(angles.y, angles.x);
        }
        else if (system.projection == Projection::LAMBERT_CONIC)
        {
            const double distance = system.scale * std::exp(-system.cone * getMercator(own.y, getEccentricity(system)));
            plane = distance * glm::dvec2(std::sin(system.cone * longitude), -std::cos(system.cone * longitude));
        }
        return {(plane.x + system.falseEasting) / system.unit, (plane.y + system.falseNorthing) / system.unit, earth.z};
    }

    bool isOnEarth(const CoordinateSystem &system, const glm::dvec3 &position)
    {
        if (!isConverted(system))
            return false;
        const glm::dvec3 earth = toEarth(system, position);
        const glm::dvec3 back = fromEarth(system, earth);
        // Not "greater than": a number that is none fails too.
        return glm::length(glm::dvec2(back - position)) * system.unit < 1.0 && std::abs(earth.y) < 0.5 * PI;
    }
}
