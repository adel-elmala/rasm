#include "rasm/copcFile.h"
#include "rasm/copcWriter.h"

#include "doctest/doctest.h"
#include "laszip/laszip_api.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <thread>
#include <tuple>
#include <unordered_set>
#include <vector>

namespace
{
    // What a point has in every format, as LASzip gives it.
    struct ScanPoint
    {
        int32_t position[3] = {};
        uint16_t intensity = 0;
        uint8_t returnNumber = 0;
        uint8_t returnCount = 0;
        uint8_t classification = 0;
        uint8_t flags = 0;
        uint8_t edges = 0;
        uint8_t channel = 0;
        uint8_t userData = 0;
        uint16_t source = 0;
        int16_t angle = 0;
        double gpsTime = 0.0;
        uint16_t rgb[4] = {};
    };

    constexpr double SCALE = 0.01;
    constexpr double OFFSET[3] = {500000.0, 4000000.0, 100.0};
    const char *const WKT = "PROJCS[\"Test\"]";
}

namespace
{
    std::string getPath(const std::string &name)
    {
        // Two builds' tests may run at once.
        static const uint32_t run = std::random_device{}();
        return (std::filesystem::temp_directory_path() / ("rasm_sort_" + std::to_string(run) + "_" + name)).string();
    }

    bool isLess(const ScanPoint &a, const ScanPoint &b)
    {
        return std::tie(a.gpsTime, a.position[0], a.position[1], a.position[2], a.intensity) < std::tie(b.gpsTime, b.position[0], b.position[1], b.position[2], b.intensity);
    }

    bool isSame(const ScanPoint &a, const ScanPoint &b)
    {
        return std::memcmp(a.position, b.position, sizeof(a.position)) == 0 && a.intensity == b.intensity && a.returnNumber == b.returnNumber && a.returnCount == b.returnCount &&
               a.classification == b.classification && a.flags == b.flags && a.edges == b.edges && a.channel == b.channel && a.userData == b.userData && a.source == b.source &&
               a.angle == b.angle && a.gpsTime == b.gpsTime && std::memcmp(a.rgb, b.rgb, sizeof(a.rgb)) == 0;
    }

    // Hills of 400 m, denser at one end, in the order of a scanner's lines.
    std::vector<ScanPoint> makeScan(uint32_t count, uint32_t format)
    {
        const bool extended = format >= 6;
        std::vector<ScanPoint> points(count);
        for (uint32_t i = 0; i < count; ++i)
        {
            const uint32_t random = i * 2654435761u;
            const double x = 400.0 * std::pow(static_cast<double>(random >> 16) / 65536.0, 2.0);
            const double y = 400.0 * static_cast<double>(i) / count;
            ScanPoint &point = points[i];
            point.position[0] = static_cast<int32_t>(x / SCALE);
            point.position[1] = static_cast<int32_t>(y / SCALE);
            point.position[2] = static_cast<int32_t>((20.0 * std::sin(x / 40.0) + static_cast<double>(random % 700) / 100.0) / SCALE);
            point.intensity = static_cast<uint16_t>(random);
            point.returnCount = static_cast<uint8_t>(1 + i % (extended ? 15 : 5));
            point.returnNumber = static_cast<uint8_t>(1 + i % point.returnCount);
            point.classification = static_cast<uint8_t>(i % (extended ? 256 : 32));
            point.flags = static_cast<uint8_t>(i % (extended ? 16 : 8));
            point.edges = static_cast<uint8_t>(i / 7 % 4);
            point.channel = static_cast<uint8_t>(extended ? i / 5 % 4 : 0);
            point.userData = static_cast<uint8_t>(i / 3);
            point.source = static_cast<uint16_t>(i / 1000);
            point.angle = static_cast<int16_t>(extended ? static_cast<int>(i % 20000) - 10000 : static_cast<int>(i % 41) - 20);
            point.gpsTime = format == 0 || format == 2 ? 0.0 : 1000.0 + i * 1e-4;
            for (uint32_t c = 0; c < 4; ++c)
            {
                const bool used = c < 3 ? format == 2 || format == 3 || format == 7 || format == 8 : format == 8;
                point.rgb[c] = static_cast<uint16_t>(used ? random >> c : 0);
            }
        }
        return points;
    }

    void writeScan(const std::string &path, const std::vector<ScanPoint> &points, uint32_t format, bool compress, double highest = 0.0)
    {
        constexpr uint16_t SIZES[] = {20, 28, 26, 34, 57, 63, 30, 36, 38};
        laszip_POINTER writer = nullptr;
        REQUIRE(laszip_create(&writer) == 0);
        laszip_header *header = nullptr;
        REQUIRE(laszip_get_header_pointer(writer, &header) == 0);
        header->version_major = 1;
        header->version_minor = 4;
        header->header_size = 375;
        header->offset_to_point_data = 375;
        header->point_data_format = static_cast<laszip_U8>(format);
        header->point_data_record_length = SIZES[format];
        header->number_of_point_records = format < 6 ? static_cast<laszip_U32>(points.size()) : 0;
        header->extended_number_of_point_records = points.size();
        header->x_scale_factor = header->y_scale_factor = header->z_scale_factor = SCALE;
        header->x_offset = OFFSET[0];
        header->y_offset = OFFSET[1];
        header->z_offset = OFFSET[2];
        header->max_x = OFFSET[0] + highest;
        header->max_y = OFFSET[1] + highest;
        header->max_z = OFFSET[2] + highest;
        header->min_x = OFFSET[0];
        header->min_y = OFFSET[1];
        header->min_z = OFFSET[2];
        REQUIRE(laszip_add_vlr(writer, "LASF_Projection", 2112, static_cast<laszip_U16>(std::strlen(WKT) + 1), "", reinterpret_cast<const laszip_U8 *>(WKT)) == 0);
        REQUIRE(laszip_open_writer(writer, path.c_str(), compress ? 1 : 0) == 0);
        laszip_point *point = nullptr;
        REQUIRE(laszip_get_point_pointer(writer, &point) == 0);
        bool written = true;
        for (const ScanPoint &source : points)
        {
            point->X = source.position[0];
            point->Y = source.position[1];
            point->Z = source.position[2];
            point->intensity = source.intensity;
            point->synthetic_flag = source.flags & 1u;
            point->keypoint_flag = source.flags >> 1 & 1u;
            point->withheld_flag = source.flags >> 2 & 1u;
            point->scan_direction_flag = source.edges & 1u;
            point->edge_of_flight_line = source.edges >> 1 & 1u;
            point->user_data = source.userData;
            point->point_source_ID = source.source;
            point->gps_time = source.gpsTime;
            std::memcpy(point->rgb, source.rgb, sizeof(source.rgb));
            if (format >= 6)
            {
                point->extended_point_type = 1;
                point->extended_return_number = source.returnNumber & 0xFu;
                point->extended_number_of_returns = source.returnCount & 0xFu;
                point->extended_classification = source.classification;
                point->extended_classification_flags = source.flags & 0xFu;
                point->extended_scanner_channel = source.channel & 3u;
                point->extended_scan_angle = source.angle;
            }
            else
            {
                point->return_number = source.returnNumber & 7u;
                point->number_of_returns = source.returnCount & 7u;
                point->classification = source.classification & 0x1Fu;
                point->scan_angle_rank = static_cast<laszip_I8>(source.angle);
            }
            written = written && laszip_write_point(writer) == 0;
        }
        CHECK(written);
        REQUIRE(laszip_close_writer(writer) == 0);
        laszip_destroy(writer);
    }

    // Every point of a file of formats 6 to 8 through LASzip alone, which needs its chunk table to find the chunks.
    std::vector<ScanPoint> readWithLaszip(const std::string &path)
    {
        laszip_POINTER reader = nullptr;
        REQUIRE(laszip_create(&reader) == 0);
        laszip_BOOL compressed = 0;
        REQUIRE(laszip_open_reader(reader, path.c_str(), &compressed) == 0);
        laszip_header *header = nullptr;
        REQUIRE(laszip_get_header_pointer(reader, &header) == 0);
        const uint64_t count = header->extended_number_of_point_records;
        REQUIRE(count > 0);
        laszip_point *point = nullptr;
        REQUIRE(laszip_get_point_pointer(reader, &point) == 0);
        std::vector<ScanPoint> points(static_cast<size_t>(count));
        bool read = true;
        for (ScanPoint &target : points)
        {
            read = read && laszip_read_point(reader) == 0;
            target = {.position = {point->X, point->Y, point->Z},
                      .intensity = point->intensity,
                      .returnNumber = point->extended_return_number,
                      .returnCount = point->extended_number_of_returns,
                      .classification = point->extended_classification,
                      .flags = point->extended_classification_flags,
                      .edges = static_cast<uint8_t>(point->scan_direction_flag | point->edge_of_flight_line << 1),
                      .channel = point->extended_scanner_channel,
                      .userData = point->user_data,
                      .source = point->point_source_ID,
                      .angle = point->extended_scan_angle,
                      .gpsTime = point->gps_time};
            std::memcpy(target.rgb, point->rgb, sizeof(target.rgb));
        }
        CHECK(read);
        // The table also finds a chunk in the middle.
        REQUIRE(laszip_seek_point(reader, static_cast<laszip_I64>(count / 2)) == 0);
        REQUIRE(laszip_read_point(reader) == 0);
        CHECK(point->X == points[static_cast<size_t>(count / 2)].position[0]);
        laszip_close_reader(reader);
        laszip_destroy(reader);
        return points;
    }

    uint64_t getCell(const rasm::PointCloudNode &root, const glm::dvec3 &position, uint32_t level)
    {
        const double cells = std::ldexp(128.0, static_cast<int>(level));
        const glm::dvec3 cell = glm::floor((position - (root.center - root.halfSize)) / (2.0 * root.halfSize) * cells);
        return static_cast<uint64_t>(level) << 60 | static_cast<uint64_t>(cell.x) << 40 | static_cast<uint64_t>(cell.y) << 20 | static_cast<uint64_t>(cell.z);
    }

    // The sorted file has the points, each in a node whose cube holds it.
    void checkSorted(const std::string &path, std::vector<ScanPoint> points, bool extended)
    {
        std::vector<ScanPoint> sorted = readWithLaszip(path);
        REQUIRE(sorted.size() == points.size());
        std::sort(sorted.begin(), sorted.end(), isLess);
        for (ScanPoint &point : points)
        {
            if (!extended)
                point.angle = static_cast<int16_t>(std::lround(point.angle / 0.006));
        }
        std::sort(points.begin(), points.end(), isLess);
        CHECK(std::equal(points.begin(), points.end(), sorted.begin(), isSame));

        rasm::CopcFile file;
        std::string error;
        const bool opened = file.open(path, error);
        CAPTURE(error);
        REQUIRE(opened);
        CHECK(file.getInfo().pointCount == points.size());
        CHECK(file.getInfo().coordinateSystem == WKT);
        uint64_t outside = 0;
        uint64_t read = 0;
        // Each cell of a node's 128^3 grid that has points in the node or below it has one in the node or above it: that is the
        // spacing the file promises. A cell is its node's level and its place in the whole cube.
        std::unordered_set<uint64_t> filled;
        std::unordered_set<uint64_t> covered;
        const std::vector<rasm::PointCloudNode> &nodes = file.getNodes();
        const uint32_t deepest = nodes.back().level;
        CHECK(deepest >= 2);
        for (uint32_t n = 0; n < nodes.size(); ++n)
        {
            rasm::PointCloudData cloud;
            REQUIRE(file.readNode(n, rasm::PointCloudScalar::NONE, cloud));
            read += cloud.positions.size();
            for (const glm::dvec3 &position : cloud.positions)
            {
                const glm::dvec3 distance = glm::abs(position - nodes[n].center);
                outside += std::max({distance.x, distance.y, distance.z}) > nodes[n].halfSize + 1e-6 ? 1 : 0;
                for (uint32_t level = 0; level <= deepest; ++level)
                {
                    const uint64_t cell = getCell(nodes[0], position, level);
                    if (level <= nodes[n].level)
                        filled.insert(cell);
                    if (level >= nodes[n].level)
                        covered.insert(cell);
                }
            }
        }
        CHECK(outside == 0);
        CHECK(read == points.size());
        uint64_t uncovered = 0;
        for (const uint64_t cell : filled)
            uncovered += covered.count(cell) == 0 ? 1 : 0;
        // The cube's corner is rounded in the file, which can move a point on a cell's border.
        CHECK(uncovered <= filled.size() / 1000);
    }

    std::string readBytes(const std::string &path)
    {
        std::ifstream file(path, std::ios::binary);
        return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    }

    void writeBytes(const std::string &path, const std::string &bytes)
    {
        std::ofstream(path, std::ios::binary | std::ios::trunc).write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    }

    uint32_t readValue(const std::string &bytes, uint64_t at)
    {
        uint32_t value = 0;
        std::memcpy(&value, bytes.data() + at, sizeof(value));
        return value;
    }

    void putValue(std::string &bytes, uint64_t at, uint32_t value) { std::memcpy(bytes.data() + at, &value, sizeof(value)); }
    void putValue(std::string &bytes, uint64_t at, uint64_t value) { std::memcpy(bytes.data() + at, &value, sizeof(value)); }
    void putValue(std::string &bytes, uint64_t at, double value) { std::memcpy(bytes.data() + at, &value, sizeof(value)); }

    // Neither the target nor a temporary file, whose names begin with the target's.
    bool isNothingLeft(const std::string &target)
    {
        const std::filesystem::path path(target);
        for (const std::filesystem::directory_entry &entry : std::filesystem::directory_iterator(path.parent_path()))
        {
            if (entry.path().filename().string().rfind(path.filename().string(), 0) == 0)
                return false;
        }
        return true;
    }
}

TEST_CASE("writeCopcFile sorts every point format, and loses nothing")
{
    const std::string source = getPath("source.laz");
    const std::string target = getPath("target.copc.laz");
    for (const uint32_t format : {0u, 1u, 2u, 3u, 6u, 7u, 8u})
    {
        CAPTURE(format);
        const std::vector<ScanPoint> points = makeScan(120000, format);
        // Compressed and not in turns; the header's bounds are wrong, as in some files.
        writeScan(source, points, format, format % 2 == 0);
        std::atomic<float> progress = 0.0f;
        std::string error;
        // The least memory: buckets of 65 536 points.
        const bool sorted = rasm::writeCopcFile({.source = source, .target = target, .memoryBudget = 1, .threads = 4, .progress = [&progress](float now)
                                                                                                                      { progress = now; }},
                                                error);
        CAPTURE(error);
        REQUIRE(sorted);
        CHECK(progress == 1.0f);
        checkSorted(target, points, format >= 6);
        std::filesystem::remove(target);
        CHECK(isNothingLeft(target));
    }
    std::filesystem::remove(source);
}

TEST_CASE("writeCopcFile splits a cell again that one stray point made too full")
{
    const std::string source = getPath("stray.laz");
    const std::string target = getPath("stray.copc.laz");
    std::vector<ScanPoint> points = makeScan(200000, 7);
    points[1234].position[0] = 2000000000; // 20 000 km away: the scan is less than a cell of the first grid
    writeScan(source, points, 7, true, 2e7);
    std::string error;
    const bool sorted = rasm::writeCopcFile({.source = source, .target = target, .memoryBudget = 1, .threads = 3}, error);
    CAPTURE(error);
    REQUIRE(sorted);
    std::vector<ScanPoint> read = readWithLaszip(target);
    REQUIRE(read.size() == points.size());
    std::sort(read.begin(), read.end(), isLess);
    std::sort(points.begin(), points.end(), isLess);
    CHECK(std::equal(points.begin(), points.end(), read.begin(), isSame));
    {
        rasm::CopcFile file;
        CHECK(file.open(target, error));
    } // Windows does not delete an open file.
    std::filesystem::remove(target);
    std::filesystem::remove(source);
}

TEST_CASE("writeCopcFile leaves no file when it stops early")
{
    const std::string source = getPath("stopped.laz");
    const std::string target = getPath("stopped.copc.laz");
    std::string error;
    CHECK_FALSE(rasm::writeCopcFile({.source = source, .target = target}, error));
    CHECK(error == "it cannot be read");
    CHECK(isNothingLeft(target));

    writeScan(source, makeScan(100000, 7), 7, true);
    const std::atomic<bool> cancel = true;
    CHECK_FALSE(rasm::writeCopcFile({.source = source, .target = target, .cancel = &cancel}, error));
    CHECK(error == "it was cancelled");
    CHECK(isNothingLeft(target));

    std::filesystem::resize_file(source, std::filesystem::file_size(source) / 2);
    CHECK_FALSE(rasm::writeCopcFile({.source = source, .target = target, .threads = 2}, error));
    CHECK_FALSE(error.empty());
    CHECK(isNothingLeft(target));
    std::filesystem::remove(source);
}

TEST_CASE("writeCopcFile needs no chunk table, and refuses damaged points")
{
    const std::string source = getPath("damaged.laz");
    const std::string target = getPath("damaged.copc.laz");
    const std::string plain = getPath("plain.laz");
    std::string error;
    const std::vector<ScanPoint> points = makeScan(100000, 7);
    writeScan(plain, points, 7, true);
    // A sorted file has chunks of changing sizes. With an empty table of them LASzip searches it for ever.
    REQUIRE(rasm::writeCopcFile({.source = plain, .target = source, .threads = 2}, error));
    const std::string good = readBytes(source);
    uint32_t pointOffset = 0;
    std::memcpy(&pointOffset, good.data() + 96, sizeof(pointOffset));
    uint64_t table = 0;
    std::memcpy(&table, good.data() + pointOffset, sizeof(table));
    std::string bytes = good;
    putValue(bytes, table + 4, uint32_t{0});
    writeBytes(source, bytes);
    CHECK(rasm::writeCopcFile({.source = source, .target = target, .threads = 2}, error));
    CAPTURE(error);
    checkSorted(target, points, true);
    std::filesystem::remove(target);

    // The sizes of two layers of the first chunk, whose sum passes 32 bits.
    bytes = good;
    putValue(bytes, pointOffset + 8 + 36 + 4, 0xFFFFFFF0u);
    putValue(bytes, pointOffset + 8 + 36 + 8, 0x40u);
    writeBytes(source, bytes);
    CHECK_FALSE(rasm::writeCopcFile({.source = source, .target = target, .threads = 2}, error));
    CHECK(error.find("damaged") != std::string::npos);
    CHECK(isNothingLeft(target));

    // The same in a file whose record names chunks too large to read each as one.
    writeScan(plain, points, 7, true);
    bytes = readBytes(plain);
    const uint32_t plainOffset = readValue(bytes, 96);
    const size_t record = bytes.find("laszip encoded");
    REQUIRE(record < plainOffset);
    putValue(bytes, record - 2 + 54 + 12, 5000000u); // the user id is 2 bytes into the record
    writeBytes(source, bytes);
    CHECK_FALSE(rasm::writeCopcFile({.source = source, .target = target, .threads = 2}, error));
    putValue(bytes, plainOffset + 8 + 36 + 4, 0xFFFFFFF0u);
    putValue(bytes, plainOffset + 8 + 36 + 8, 0x4000u);
    writeBytes(source, bytes);
    CHECK_FALSE(rasm::writeCopcFile({.source = source, .target = target, .threads = 2}, error));
    CHECK(error.find("damaged") != std::string::npos);
    CHECK(isNothingLeft(target));

    // More points than there are.
    bytes = good;
    putValue(bytes, 247, uint64_t{100001});
    writeBytes(source, bytes);
    CHECK_FALSE(rasm::writeCopcFile({.source = source, .target = target, .threads = 2}, error));
    CHECK(isNothingLeft(target));

    // Positions that no cube holds.
    bytes = good;
    putValue(bytes, 131, 1e300);
    writeBytes(source, bytes);
    CHECK_FALSE(rasm::writeCopcFile({.source = source, .target = target, .threads = 2}, error));
    CHECK(error == "its scale or its offset makes impossible positions");
    CHECK(isNothingLeft(target));
    std::filesystem::remove(source);
    std::filesystem::remove(plain);
}

TEST_CASE("writeCopcFile writes the same target twice at once")
{
    const std::string source = getPath("twice.laz");
    const std::string target = getPath("twice.copc.laz");
    const std::vector<ScanPoint> points = makeScan(200000, 7);
    writeScan(source, points, 7, true);
    std::string errors[2];
    bool sorted[2] = {};
    const auto write = [&](size_t i)
    { sorted[i] = rasm::writeCopcFile({.source = source, .target = target, .threads = 2}, errors[i]); };
    std::thread other(write, size_t{1});
    write(0);
    other.join();
    CAPTURE(errors[0]);
    CAPTURE(errors[1]);
    // Windows may refuse to replace the file at the moment the other one is renamed.
    CHECK((sorted[0] || sorted[1]));
    checkSorted(target, points, true);
    std::filesystem::remove(target);
    CHECK(isNothingLeft(target));
    std::filesystem::remove(source);
}
