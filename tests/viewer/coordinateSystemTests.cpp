#include "viewer/coordinateSystem.h"

#include "doctest/doctest.h"

#include <cmath>
#include <string>

// The expected longitudes and latitudes are PROJ's (9.8.1), for the same numbers.

namespace
{
    const std::string NAD83 = R"(GEOGCS["NAD83",DATUM["North_American_Datum_1983",SPHEROID["GRS 1980",6378137,298.257222101]],PRIMEM["Greenwich",0],UNIT["degree",0.0174532925199433]])";
    const std::string WGS84 = R"(GEOGCS["WGS 84",DATUM["WGS_1984",SPHEROID["WGS 84",6378137,298.257223563]],PRIMEM["Greenwich",0],UNIT["degree",0.0174532925199433]])";
    const std::string OREGON = R"(PROJCS["NAD83 / Oregon GIC Lambert ft",)" + NAD83 +
                               R"(,PROJECTION["Lambert_Conformal_Conic_2SP"],PARAMETER["latitude_of_origin",41.75],PARAMETER["central_meridian",-120.5],PARAMETER["standard_parallel_1",43],)"
                               R"(PARAMETER["standard_parallel_2",45.5],PARAMETER["false_easting",1312335.958],PARAMETER["false_northing",0],UNIT["foot",0.3048],AXIS["Easting",EAST],AXIS["Northing",NORTH]])";

    std::string makeTransverse(const std::string &base, const char *parameters)
    {
        return R"(PROJCS["A name, with (signs) [in] it",)" + base + R"(,PROJECTION["Transverse_Mercator"],)" + parameters + R"(,UNIT["metre",1]])";
    }

    // The place, and the way back to the same position. In degrees; a ten-millionth is a centimetre.
    void checkPlace(const std::string &wkt, const glm::dvec3 &position, double longitude, double latitude)
    {
        CAPTURE(wkt);
        const viewer::CoordinateSystem system = viewer::parseCoordinateSystem(wkt);
        REQUIRE(viewer::isConverted(system));
        CHECK(viewer::isOnEarth(system, position));
        const glm::dvec3 earth = viewer::toEarth(system, position);
        CHECK(std::abs(glm::degrees(earth.x) - longitude) < 1e-8);
        CHECK(std::abs(glm::degrees(earth.y) - latitude) < 1e-8);
        // The way through another ellipsoid drops the height, which moves an old datum's place by less than a millimetre.
        const bool oldDatum = system.datumOffset != glm::dvec3(0.0);
        CHECK(glm::length(viewer::fromEarth(system, earth) - position) * system.unit < (oldDatum ? 1e-2 : 1e-6));
        CHECK_FALSE(system.rough);
    }
}

TEST_CASE("The heights have the unit of the height system, else the one of the map")
{
    const auto getHeightUnit = [](const std::string &text)
    { return viewer::parseCoordinateSystem(text).heightUnit; };
    const std::string datum = R"(VERT_DATUM["NAVD88",2005])";
    CHECK(getHeightUnit(OREGON) == doctest::Approx(0.3048));
    CHECK(getHeightUnit(R"(COMPD_CS["both",)" + OREGON + R"(,VERT_CS["metres",)" + datum + R"(,UNIT["metre",1]]])") == 1.0);
    CHECK(getHeightUnit(R"(COMPD_CS["both",)" + OREGON + R"(,VERT_CS["feet",)" + datum + R"(,UNIT["US survey foot",0.304800609601219],AXIS["Up",UP]]])") == doctest::Approx(0.304800609601219));
    CHECK(getHeightUnit(R"(COMPD_CS["both",)" + OREGON + R"(,VERT_CS["none",)" + datum + R"(]])") == 1.0);
    CHECK(viewer::makeUtmSystem(31, false).heightUnit == 1.0);
}

TEST_CASE("A coordinate system in WKT 1 takes positions to longitude and latitude and back")
{
    checkPlace(OREGON, {637000.0, 851000.0, 400.0}, -123.0698310726, 44.0556491241);
    checkPlace(R"(COMPD_CS["both",)" + OREGON + R"(,VERT_CS["NAVD88 height ftUS",VERT_DATUM["NAVD88",2005],UNIT["US survey foot",0.304800609601219]]])", {637000.0, 851000.0, 400.0}, -123.0698310726, 44.0556491241);
    checkPlace(makeTransverse(WGS84, R"(PARAMETER["latitude_of_origin",0],PARAMETER["central_meridian",-117],PARAMETER["scale_factor",0.9996],PARAMETER["false_easting",500000],PARAMETER["false_northing",0])"), {371000.0, 3758000.0, 0.0},
               -118.3960978489, 33.9545995007);
    // The origin is the south pole, which a rounded degree lies beyond.
    checkPlace(makeTransverse(WGS84, R"(PARAMETER["latitude_of_origin",-90],PARAMETER["central_meridian",-60],PARAMETER["scale_factor",1],PARAMETER["false_easting",5500000],PARAMETER["false_northing",0])"), {5636000.0, 6170000.0, 0.0},
               -58.5173302473, -34.6067434709);
    // A cone in the south.
    checkPlace(R"(PROJCS["GDA94 / Vicgrid",)" + NAD83 +
                   R"(,PROJECTION["Lambert_Conformal_Conic_2SP"],PARAMETER["latitude_of_origin",-37],PARAMETER["central_meridian",145],PARAMETER["standard_parallel_1",-36],)"
                   R"(PARAMETER["standard_parallel_2",-38],PARAMETER["false_easting",2500000],PARAMETER["false_northing",2500000],UNIT["metre",1]])",
               {2497000.0, 2409000.0, 0.0}, 144.9659254678, -37.8200198540);
    // Esri's names.
    checkPlace(R"(PROJCS["NAD_1983_Oregon_Statewide_Lambert_Feet_Intl",GEOGCS["GCS_North_American_1983",DATUM["D_North_American_1983",SPHEROID["GRS_1980",6378137.0,298.257222101]],PRIMEM["Greenwich",0.0],)"
               R"(UNIT["Degree",0.0174532925199433]],PROJECTION["Lambert_Conformal_Conic"],PARAMETER["False_Easting",1312335.958],PARAMETER["False_Northing",0.0],PARAMETER["Central_Meridian",-120.5],)"
               R"(PARAMETER["Standard_Parallel_1",43.0],PARAMETER["Standard_Parallel_2",45.5],PARAMETER["Latitude_Of_Origin",41.75],UNIT["foot",0.3048]])",
               {637000.0, 851000.0, 0.0}, -123.0698310726, 44.0556491241);
}

TEST_CASE("A coordinate system in WKT 2 does the same")
{
    checkPlace(R"(PROJCRS["RGF93 v1 / Lambert-93",BASEGEOGCRS["RGF93 v1",DATUM["Reseau Geodesique Francais 1993 v1",ELLIPSOID["GRS 1980",6378137,298.257222101,LENGTHUNIT["metre",1]]],)"
               R"w(PRIMEM["Greenwich",0,ANGLEUNIT["degree",0.0174532925199433]]],CONVERSION["Lambert-93",METHOD["Lambert Conic Conformal (2SP)"],)w"
               R"(PARAMETER["Latitude of false origin",46.5,ANGLEUNIT["degree",0.0174532925199433]],PARAMETER["Longitude of false origin",3,ANGLEUNIT["degree",0.0174532925199433]],)"
               R"(PARAMETER["Latitude of 1st standard parallel",49,ANGLEUNIT["degree",0.0174532925199433]],PARAMETER["Latitude of 2nd standard parallel",44,ANGLEUNIT["degree",0.0174532925199433]],)"
               R"(PARAMETER["Easting at false origin",700000,LENGTHUNIT["metre",1]],PARAMETER["Northing at false origin",6600000,LENGTHUNIT["metre",1]]],CS[Cartesian,2],)"
               R"(AXIS["easting (X) axis",east,ORDER[1],LENGTHUNIT["metre",1]],AXIS["northing (Y) axis",north,ORDER[2],LENGTHUNIT["metre",1]]])",
               {652000.0, 6862000.0, 35.0}, 2.3458119587, 48.8562481410);
    checkPlace(R"(PROJCRS["WGS 84 / Pseudo-Mercator",BASEGEOGCRS["WGS 84",ENSEMBLE["World Geodetic System 1984 ensemble",MEMBER["World Geodetic System 1984 (Transit), the first"],)"
               R"(ELLIPSOID["WGS 84",6378137,298.257223563,LENGTHUNIT["metre",1]],ENSEMBLEACCURACY[2.0]]],CONVERSION["Popular Visualisation Pseudo-Mercator",)"
               R"(METHOD["Popular Visualisation Pseudo Mercator"],PARAMETER["Longitude of natural origin",0,ANGLEUNIT["degree",0.0174532925199433]]],CS[Cartesian,2],LENGTHUNIT["metre",1]])",
               {-13692297.0, 5470000.0, 0.0}, -122.9999966980, 44.0294450248);
}

TEST_CASE("Web Mercator is known by GDAL's extension and by Esri's name, and a Mercator on the ellipsoid is not it")
{
    const std::string head = R"(PROJCS["Mercator",)" + WGS84 + R"(,PROJECTION["Mercator_1SP"],PARAMETER["central_meridian",0],PARAMETER["scale_factor",1],UNIT["metre",1])";
    checkPlace(head + R"(,EXTENSION["PROJ4","+proj=merc +a=6378137 +b=6378137 +lat_ts=0 +units=m +nadgrids=@null"]])", {-13692297.0, 5470000.0, 0.0}, -122.9999966980, 44.0294450248);
    checkPlace(R"(PROJCS["WGS_1984_Web_Mercator_Auxiliary_Sphere",)" + WGS84 + R"(,PROJECTION["Mercator_Auxiliary_Sphere"],PARAMETER["Central_Meridian",0.0],UNIT["Meter",1.0]])", {-13692297.0, 5470000.0, 0.0},
               -122.9999966980, 44.0294450248);
    CHECK_FALSE(viewer::isConverted(viewer::parseCoordinateSystem(head + "]")));
}

TEST_CASE("Earth-centered coordinates have a longitude, a latitude and a height over the ellipsoid")
{
    const std::string wkt = R"(GEOCCS["WGS 84",DATUM["WGS_1984",SPHEROID["WGS 84",6378137,298.257223563]],PRIMEM["Greenwich",0],UNIT["metre",1],AXIS["Geocentric X",OTHER]])";
    const glm::dvec3 position(4201000.0, 168000.0, 4780000.0);
    checkPlace(wkt, position, 2.2900653697, 48.8567927975);
    checkPlace(R"(GEODCRS["WGS 84",DATUM["World Geodetic System 1984",ELLIPSOID["WGS 84",6378137,298.257223563]],CS[Cartesian,3],AXIS["the (X) axis",geocentricX,LENGTHUNIT["metre",1]]])", position, 2.2900653697, 48.8567927975);
    const viewer::CoordinateSystem system = viewer::parseCoordinateSystem(wkt);
    CHECK(viewer::toEarth(system, position).z == doctest::Approx(-126.7464).epsilon(1e-6));
    // The pole, where the distance to the axis is no help.
    CHECK(viewer::toEarth(system, {0.0, 0.0, -6356762.314245}).z == doctest::Approx(10.0).epsilon(1e-6));
}

TEST_CASE("An old datum is moved to WGS 84")
{
    // By its name, turned and scaled too.
    const std::string airy = R"(GEOGCS["OSGB36",DATUM["Ordnance_Survey_of_Great_Britain_1936",SPHEROID["Airy 1830",6377563.396,299.3249646]],PRIMEM["Greenwich",0],UNIT["degree",0.0174532925199433]])";
    const char *grid = R"(PARAMETER["latitude_of_origin",49],PARAMETER["central_meridian",-2],PARAMETER["scale_factor",0.9996012717],PARAMETER["false_easting",400000],PARAMETER["false_northing",-100000])";
    checkPlace(makeTransverse(airy, grid), {530000.0, 180000.0, 0.0}, -0.1283539405, 51.5039908276);
    // By the numbers in the file, whatever its name.
    const std::string shifted = R"(GEOGCS["own",DATUM["own",SPHEROID["Airy 1830",6377563.396,299.3249646],TOWGS84[446.448,-125.157,542.06,0.15,0.247,0.842,-20.489]],PRIMEM["Greenwich",0],UNIT["degree",0.0174532925199433]])";
    checkPlace(makeTransverse(shifted, grid), {530000.0, 180000.0, 0.0}, -0.1283539405, 51.5039908276);
    // Neither: the place is only roughly right, and says so.
    const std::string unknown = R"(GEOGCS["own",DATUM["own",SPHEROID["Airy 1830",6377563.396,299.3249646]],PRIMEM["Greenwich",0],UNIT["degree",0.0174532925199433]])";
    CHECK(viewer::parseCoordinateSystem(makeTransverse(unknown, grid)).rough);
    // A modern ellipsoid does not make a datum WGS 84's: this one is 320 m away.
    const std::string greek = R"(GEOGCS["GGRS87",DATUM["Greek_Geodetic_Reference_System_1987",SPHEROID["GRS 1980",6378137,298.257222101]],PRIMEM["Greenwich",0],UNIT["degree",0.0174532925199433]])";
    checkPlace(makeTransverse(greek, R"(PARAMETER["latitude_of_origin",0],PARAMETER["central_meridian",24],PARAMETER["scale_factor",0.9996],PARAMETER["false_easting",500000],PARAMETER["false_northing",0])"), {476000.0, 4204000.0, 0.0}, 23.7284001293, 37.9859228007);
    // Angles in grads, from Paris.
    checkPlace(R"(PROJCS["NTF (Paris) / Lambert zone II",GEOGCS["NTF",DATUM["Nouvelle_Triangulation_Francaise_Paris",SPHEROID["Clarke 1880 (IGN) ellipsoid",6378249.2,293.466021293627]],)"
               R"(PRIMEM["Paris",2.33722917],UNIT["grad",0.0157079632679489]],PROJECTION["Lambert_Conformal_Conic_1SP"],PARAMETER["latitude_of_origin",52],PARAMETER["central_meridian",0],)"
               R"(PARAMETER["scale_factor",0.99987742],PARAMETER["false_easting",600000],PARAMETER["false_northing",2200000],UNIT["metre",1]])",
               {600000.0, 2428000.0, 0.0}, 2.3365056660, 48.8503465927);
}

TEST_CASE("A UTM zone can be chosen, north and south")
{
    const glm::dvec3 north = glm::degrees(viewer::toEarth(viewer::makeUtmSystem(11, false), {371000.0, 3758000.0, 0.0}));
    CHECK(north.x == doctest::Approx(-118.3960978489).epsilon(1e-10));
    CHECK(north.y == doctest::Approx(33.9545995007).epsilon(1e-10));
    const glm::dvec3 south = glm::degrees(viewer::toEarth(viewer::makeUtmSystem(33, true), {262000.0, 6243000.0, 0.0}));
    CHECK(south.x == doctest::Approx(12.4253302373).epsilon(1e-10));
    CHECK(south.y == doctest::Approx(-33.9265697738).epsilon(1e-10));
    // Positions of no UTM zone, and none at all.
    CHECK_FALSE(viewer::isOnEarth(viewer::makeUtmSystem(11, false), {0.0, 4e7, 0.0}));
    CHECK_FALSE(viewer::isOnEarth(viewer::makeUtmSystem(11, false), {std::nan(""), 0.0, 0.0}));
}

TEST_CASE("A coordinate system that is not known, or is broken, is not converted")
{
    CHECK(viewer::parseCoordinateSystem(WGS84).projection == viewer::Projection::DEGREES);
    CHECK(viewer::parseCoordinateSystem(R"(GEOGCRS["WGS 84",CS[ellipsoidal,2]])").projection == viewer::Projection::DEGREES);
    CHECK(viewer::parseCoordinateSystem("").projection == viewer::Projection::NONE);
    CHECK(viewer::parseCoordinateSystem("not a system").projection == viewer::Projection::NONE);
    CHECK(viewer::parseCoordinateSystem(R"(LOCAL_CS["site",UNIT["metre",1]])").projection == viewer::Projection::NONE);
    CHECK(viewer::parseCoordinateSystem(R"(PROJCS["swiss",)" + WGS84 + R"(,PROJECTION["Hotine_Oblique_Mercator_Azimuth_Center"],UNIT["metre",1]])").projection == viewer::Projection::NONE);
    // Cut short anywhere, nested without end, and numbers that are none: no crash, and never a place that is no number.
    for (size_t size = 0; size < OREGON.size(); ++size)
    {
        const viewer::CoordinateSystem system = viewer::parseCoordinateSystem(OREGON.substr(0, size));
        const glm::dvec3 earth = viewer::toEarth(system, {637000.0, 851000.0, 0.0});
        CHECK((!viewer::isConverted(system) || std::isfinite(earth.x + earth.y) || !viewer::isOnEarth(system, {637000.0, 851000.0, 0.0})));
    }
    CHECK(viewer::parseCoordinateSystem(OREGON + std::string(2u << 20, ' ')).projection == viewer::Projection::NONE);
    // Earth-centered with broken numbers is still Earth-centered, so that the scan stands upright.
    CHECK(viewer::parseCoordinateSystem(R"(GEOCCS["own",DATUM["own",SPHEROID["own"]],UNIT["metre"]])").projection == viewer::Projection::GEOCENTRIC);
    std::string nested;
    for (int i = 0; i < 100000; ++i)
        nested += "A[";
    CHECK(viewer::parseCoordinateSystem(nested).projection == viewer::Projection::NONE);
    CHECK_FALSE(viewer::isConverted(viewer::parseCoordinateSystem(makeTransverse(WGS84, R"(PARAMETER["central_meridian",east])"))));
    CHECK_FALSE(viewer::isConverted(viewer::parseCoordinateSystem(R"(PROJCS["flat",)" + WGS84 + R"(,PROJECTION["Lambert_Conformal_Conic_2SP"],PARAMETER["standard_parallel_1",30],PARAMETER["standard_parallel_2",-30],UNIT["metre",1]])")));
}
