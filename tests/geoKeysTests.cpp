#include "assets/geoKeys.h"

#include "doctest/doctest.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

namespace
{
    struct GeoKey
    {
        uint16_t id = 0;
        double value = 0.0;
        bool isDouble = false;
    };

    void putU16(std::vector<uint8_t> &bytes, size_t value)
    {
        bytes.push_back(static_cast<uint8_t>(value));
        bytes.push_back(static_cast<uint8_t>(value >> 8));
    }

    void addRecord(std::vector<uint8_t> &records, uint16_t id, const std::vector<uint8_t> &content)
    {
        const char user[18] = "\0\0LASF_Projection";
        records.insert(records.end(), user, user + 18);
        putU16(records, id);
        putU16(records, content.size());
        records.resize(records.size() + 32, 0);
        records.insert(records.end(), content.begin(), content.end());
    }

    // The records of a LAS file, with their headers.
    std::vector<uint8_t> makeRecords(std::initializer_list<GeoKey> keys)
    {
        std::vector<uint8_t> directory;
        std::vector<uint8_t> doubles;
        for (const size_t value : {size_t{1}, size_t{1}, size_t{0}, keys.size()})
            putU16(directory, value);
        for (const GeoKey &key : keys)
        {
            putU16(directory, key.id);
            putU16(directory, key.isDouble ? 34736 : 0);
            putU16(directory, 1);
            putU16(directory, key.isDouble ? doubles.size() / 8 : static_cast<size_t>(key.value));
            if (key.isDouble)
            {
                doubles.resize(doubles.size() + 8);
                std::memcpy(doubles.data() + doubles.size() - 8, &key.value, 8);
            }
        }
        std::vector<uint8_t> records;
        addRecord(records, 34735, directory);
        if (!doubles.empty())
            addRecord(records, 34736, doubles);
        return records;
    }

    bool contains(const std::string &text, const char *part)
    {
        return text.find(part) != std::string::npos;
    }
}

TEST_CASE("makeGeoKeyWkt names a UTM zone by its EPSG code")
{
    const std::string north = rasm::makeGeoKeyWkt(makeRecords({{1024, 1}, {3072, 26910}, {3076, 9001}}));
    CHECK(north == R"(PROJCS["NAD83 / UTM zone 10N",GEOGCS["NAD83",DATUM["North_American_Datum_1983",SPHEROID["GRS 1980",6378137,298.257222101]],PRIMEM["Greenwich",0],)"
                   R"(UNIT["degree",0.0174532925199433],AUTHORITY["EPSG","4269"]],PROJECTION["Transverse_Mercator"],PARAMETER["latitude_of_origin",0],PARAMETER["central_meridian",-123],)"
                   R"(PARAMETER["scale_factor",0.9996],PARAMETER["false_easting",500000],PARAMETER["false_northing",0],UNIT["metre",1],AXIS["Easting",EAST],AXIS["Northing",NORTH],AUTHORITY["EPSG","26910"]])");
    const std::string south = rasm::makeGeoKeyWkt(makeRecords({{1024, 1}, {3072, 32756}}));
    CHECK(contains(south, R"(PROJCS["WGS 84 / UTM zone 56S")"));
    CHECK(contains(south, R"(PARAMETER["central_meridian",153])"));
    CHECK(contains(south, R"(PARAMETER["false_northing",10000000])"));
    CHECK(contains(rasm::makeGeoKeyWkt(makeRecords({{1024, 1}, {3072, 2958}})), R"("NAD83(CSRS) / UTM zone 17N")"));
    // In feet, which its code would deny.
    const std::string feet = rasm::makeGeoKeyWkt(makeRecords({{1024, 1}, {3072, 26910}, {3076, 9002}}));
    CHECK(contains(feet, R"(PARAMETER["false_easting",1640419.94750656],PARAMETER["false_northing",0],UNIT["foot",0.3048],AXIS["Easting",EAST],AXIS["Northing",NORTH]])"));
    // By its datum and its projection's code.
    CHECK(contains(rasm::makeGeoKeyWkt(makeRecords({{1024, 1}, {2048, 4269}, {3072, 32767}, {3074, 16016}})), R"("NAD83 / UTM zone 16N")"));
}

TEST_CASE("makeGeoKeyWkt writes a projection whose numbers the keys hold")
{
    const std::string lambert = rasm::makeGeoKeyWkt(makeRecords({{1024, 1}, {2048, 4269}, {3072, 32767}, {3075, 8}, {3076, 9002}, {3078, 43.0, true}, {3079, 45.5, true}, {3084, -120.5, true}, {3085, 41.75, true}, {3086, 1312335.958, true}, {3087, 0.0, true}}));
    CHECK(contains(lambert, R"(PROJECTION["Lambert_Conformal_Conic_2SP"],PARAMETER["latitude_of_origin",41.75],PARAMETER["central_meridian",-120.5],PARAMETER["standard_parallel_1",43],)"
                            R"(PARAMETER["standard_parallel_2",45.5],PARAMETER["false_easting",1312335.958],PARAMETER["false_northing",0],UNIT["foot",0.3048])"));
    const std::string transverse = rasm::makeGeoKeyWkt(makeRecords({{1024, 1}, {2050, 6326}, {3075, 1}, {3076, 9003}, {3080, -73.5, true}, {3081, 0.0, true}, {3082, 304800.0, true}, {3092, 0.9999, true}}));
    CHECK(contains(transverse, R"(PROJECTION["Transverse_Mercator"],PARAMETER["latitude_of_origin",0],PARAMETER["central_meridian",-73.5],PARAMETER["scale_factor",0.9999],PARAMETER["false_easting",304800])"));
    CHECK(contains(transverse, R"(UNIT["US survey foot",0.304800609601219])"));
    CHECK(contains(rasm::makeGeoKeyWkt(makeRecords({{1024, 1}, {3072, 3857}})), R"(PROJECTION["Mercator_Auxiliary_Sphere"])"));
}

TEST_CASE("makeGeoKeyWkt says in which unit the heights are")
{
    const std::string feet = rasm::makeGeoKeyWkt(makeRecords({{1024, 1}, {3072, 26910}, {3076, 9001}, {4096, 5703}, {4099, 9003}}));
    CHECK(feet.rfind(R"(COMPD_CS["NAD83 / UTM zone 10N + height",PROJCS["NAD83 / UTM zone 10N",)", 0) == 0);
    CHECK(contains(feet, R"(AUTHORITY["EPSG","26910"]],VERT_CS["height",VERT_DATUM["unnamed",2005],UNIT["US survey foot",0.304800609601219],AXIS["Up",UP]]])"));
    // By the height system's own code.
    CHECK(contains(rasm::makeGeoKeyWkt(makeRecords({{1024, 1}, {3072, 26910}, {4096, 8228}})), R"(UNIT["foot",0.3048],AXIS["Up",UP]]])"));
    // Neither says a unit.
    CHECK_FALSE(contains(rasm::makeGeoKeyWkt(makeRecords({{1024, 1}, {3072, 26910}, {4096, 5103}})), "VERT_CS"));
}

TEST_CASE("makeGeoKeyWkt tells degrees and Earth-centered coordinates apart")
{
    CHECK(rasm::makeGeoKeyWkt(makeRecords({{1024, 2}, {2048, 4326}})).rfind("GEOGCS[\"WGS 84\"", 0) == 0);
    CHECK(rasm::makeGeoKeyWkt(makeRecords({{1024, 3}, {2048, 4326}})).rfind("GEOCCS[\"WGS 84\"", 0) == 0);
}

TEST_CASE("makeGeoKeyWkt is empty for a system it does not know, and for broken records")
{
    CHECK(rasm::makeGeoKeyWkt({}).empty());
    CHECK(rasm::makeGeoKeyWkt(makeRecords({})).empty());
    CHECK(rasm::makeGeoKeyWkt(makeRecords({{1024, 1}, {3072, 2285}, {2048, 4269}})).empty());                                  // a state plane by its code alone
    CHECK(rasm::makeGeoKeyWkt(makeRecords({{1024, 1}, {2048, 4269}, {3075, 1}, {3080, -73.5, true}, {3076, 32767}})).empty()); // a unit without a size
    CHECK(rasm::makeGeoKeyWkt(makeRecords({{1024, 1}, {2048, 4269}, {3075, 1}, {3080, -73.5, true}, {2054, 9105}})).empty());  // angles in grads
    CHECK(rasm::makeGeoKeyWkt(makeRecords({{1024, 1}, {2048, 4269}, {3075, 1}})).empty());                                     // a projection without its place
    CHECK(rasm::makeGeoKeyWkt(makeRecords({{1024, 1}, {3072, 1e300, true}, {3074, -1e300, true}})).empty());                   // a code that is none
    CHECK(rasm::makeGeoKeyWkt(makeRecords({{1024, 1}, {2048, 4269}, {3075, 1}, {3080, std::nan(""), true}})).empty());         // no number
    const std::vector<uint8_t> whole = makeRecords({{1024, 1}, {2048, 4269}, {3075, 1}, {3080, -73.5, true}});
    for (size_t size = 0; size < whole.size(); ++size)
        CHECK_NOTHROW(rasm::makeGeoKeyWkt(std::vector<uint8_t>(whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(size))));
}
