#include "rasm/copcFile.h"

#include "doctest/doctest.h"
#include "laszip/laszip_api.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

namespace
{
    struct CopcPoint
    {
        glm::ivec3 steps = glm::ivec3(0); // of 1 cm from the cube's low corner
        uint16_t intensity = 0;
        uint16_t rgb[3] = {};
    };

    struct CopcNode
    {
        int32_t key[4] = {}; // level, x, y, z
        std::vector<CopcPoint> points;
        uint64_t offset = 0;
        int32_t bytes = 0;
    };

    // Deletes the file at the end of its scope. Made before the CopcFile that opens it, so that one is closed first:
    // Windows does not delete an open file.
    struct RemovedFile
    {
        explicit RemovedFile(const std::string &path) : path(path) {}
        ~RemovedFile()
        {
            std::error_code ignored;
            std::filesystem::remove(path, ignored);
        }
        RemovedFile(const RemovedFile &) = delete;
        RemovedFile &operator=(const RemovedFile &) = delete;
        std::string path;
    };

    constexpr size_t HEADER = 375;
    constexpr size_t RECORD_HEADER = 54;
    constexpr size_t INFO = HEADER + RECORD_HEADER; // the COPC info record's content
    constexpr double HALF_SIZE = 64.0;
    constexpr double SPACING = 2.0;
    const glm::dvec3 CENTER = glm::dvec3(500000.0, 4000000.0, 100.0);
    const char *const WKT = "PROJCS[\"Test\"]";
}

namespace
{
    void put(std::string &bytes, size_t at, const void *value, size_t size)
    {
        if (bytes.size() < at + size)
            bytes.resize(at + size, '\0');
        std::memcpy(bytes.data() + at, value, size);
    }

    void putU16(std::string &bytes, size_t at, uint16_t v) { put(bytes, at, &v, 2); }
    void putU32(std::string &bytes, size_t at, uint32_t v) { put(bytes, at, &v, 4); }
    void putI32(std::string &bytes, size_t at, int32_t v) { put(bytes, at, &v, 4); }
    void putU64(std::string &bytes, size_t at, uint64_t v) { put(bytes, at, &v, 8); }
    void putF64(std::string &bytes, size_t at, double v) { put(bytes, at, &v, 8); }

    // Points spread through the node's cube.
    CopcNode makeNode(int32_t level, int32_t x, int32_t y, int32_t z, uint32_t count, uint16_t colorScale)
    {
        CopcNode node = {.key = {level, x, y, z}};
        const int32_t size = 12800 >> level;
        for (uint32_t i = 0; i < count; ++i)
        {
            const uint32_t random = i * 2654435761u;
            CopcPoint point = {.steps = glm::ivec3(x, y, z) * size + glm::ivec3(static_cast<int32_t>(random % 1021), static_cast<int32_t>(random / 1021 % 1019), static_cast<int32_t>(random / 7 % 1013)) * size / 1024,
                               .intensity = static_cast<uint16_t>(i * 7)};
            for (uint32_t c = 0; c < 3; ++c)
                point.rgb[c] = static_cast<uint16_t>((i * (2 * c + 1)) % 256 * colorScale);
            node.points.push_back(point);
        }
        return node;
    }

    // The node's points as a LAZ file of their own, whose one chunk is the node's bytes in a COPC file.
    std::string writeLaz(const CopcNode &node, uint32_t format)
    {
        std::ostringstream stream(std::ios::binary);
        laszip_POINTER writer = nullptr;
        REQUIRE(laszip_create(&writer) == 0);
        laszip_header *header = nullptr;
        REQUIRE(laszip_get_header_pointer(writer, &header) == 0);
        header->version_major = 1;
        header->version_minor = 4;
        header->header_size = HEADER;
        header->offset_to_point_data = HEADER;
        header->point_data_format = static_cast<laszip_U8>(format);
        header->point_data_record_length = format == 6 ? 30 : 36;
        header->extended_number_of_point_records = node.points.size();
        header->x_scale_factor = header->y_scale_factor = header->z_scale_factor = 0.01;
        header->x_offset = CENTER.x - HALF_SIZE;
        header->y_offset = CENTER.y - HALF_SIZE;
        header->z_offset = CENTER.z - HALF_SIZE;
        REQUIRE(laszip_set_chunk_size(writer, 1000000) == 0);
        REQUIRE(laszip_open_writer_stream(writer, stream, 1, 0) == 0);
        laszip_point *point = nullptr;
        REQUIRE(laszip_get_point_pointer(writer, &point) == 0);
        for (const CopcPoint &source : node.points)
        {
            point->X = source.steps.x;
            point->Y = source.steps.y;
            point->Z = source.steps.z;
            point->intensity = source.intensity;
            point->extended_point_type = 1;
            point->extended_return_number = 1;
            point->extended_number_of_returns = 1;
            for (int c = 0; c < 3; ++c)
                point->rgb[c] = source.rgb[c];
            REQUIRE(laszip_write_point(writer) == 0);
        }
        REQUIRE(laszip_close_writer(writer) == 0);
        laszip_destroy(writer);
        return stream.str();
    }

    void putEntry(std::string &bytes, size_t at, const int32_t *key, uint64_t offset, int32_t size, int32_t points)
    {
        for (size_t k = 0; k < 4; ++k)
            putI32(bytes, at + 4 * k, key[k]);
        putU64(bytes, at + 16, offset);
        putI32(bytes, at + 24, size);
        putI32(bytes, at + 28, points);
    }

    // A COPC file: the header, the info, LASzip and WKT records, the nodes' chunks, and a hierarchy of two pages, the
    // second with the last node alone.
    std::string writeCopc(std::vector<CopcNode> nodes, uint32_t format)
    {
        std::string bytes;
        uint64_t count = 0;
        for (CopcNode &node : nodes)
        {
            const std::string laz = writeLaz(node, format);
            uint32_t pointOffset = 0;
            int64_t table = 0;
            std::memcpy(&pointOffset, laz.data() + 96, 4);
            std::memcpy(&table, laz.data() + pointOffset, 8);
            if (bytes.empty())
            {
                bytes = laz.substr(0, HEADER);
                bytes.resize(INFO + 160, '\0');
                put(bytes, HEADER + 2, "copc", 4);
                putU16(bytes, HEADER + 18, 1);
                putU16(bytes, HEADER + 20, 160);
                bytes += laz.substr(HEADER, pointOffset - HEADER); // LASzip's record
                const size_t wkt = bytes.size();
                put(bytes, wkt + 2, "LASF_Projection", 15);
                putU16(bytes, wkt + 18, 2112);
                putU16(bytes, wkt + 20, static_cast<uint16_t>(std::strlen(WKT) + 1));
                put(bytes, wkt + RECORD_HEADER, WKT, std::strlen(WKT) + 1);
                putU32(bytes, 96, static_cast<uint32_t>(bytes.size()));
                putU32(bytes, 100, 3);
                putU64(bytes, bytes.size(), 0); // the chunk table's place, which RASM does not read
            }
            node.offset = bytes.size();
            node.bytes = static_cast<int32_t>(static_cast<size_t>(table) - pointOffset - 8);
            bytes += laz.substr(pointOffset + 8, static_cast<size_t>(node.bytes));
            count += node.points.size();
        }
        const size_t second = bytes.size();
        const CopcNode &last = nodes.back();
        putEntry(bytes, second, last.key, last.offset, last.bytes, static_cast<int32_t>(last.points.size()));
        const size_t first = bytes.size();
        for (size_t n = 0; n + 1 < nodes.size(); ++n)
            putEntry(bytes, bytes.size(), nodes[n].key, nodes[n].offset, nodes[n].bytes, static_cast<int32_t>(nodes[n].points.size()));
        putEntry(bytes, bytes.size(), last.key, second, 32, -1);

        putU32(bytes, 107, 0);
        putU64(bytes, 247, count);
        for (int a = 0; a < 3; ++a)
        {
            putF64(bytes, 179 + 16 * a, CENTER[a] + HALF_SIZE);
            putF64(bytes, 187 + 16 * a, CENTER[a] - HALF_SIZE);
            putF64(bytes, INFO + 8 * a, CENTER[a]);
        }
        putF64(bytes, INFO + 24, HALF_SIZE);
        putF64(bytes, INFO + 32, SPACING);
        putU64(bytes, INFO + 40, first);
        putU64(bytes, INFO + 48, bytes.size() - first);
        return bytes;
    }

    std::string writeFile(const std::string &name, const std::string &bytes)
    {
        const std::filesystem::path path = std::filesystem::temp_directory_path() / ("rasm_" + name);
        std::ofstream out(path, std::ios::binary);
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        return path.string();
    }

    // Two nodes that share no parent but the root: the second's is in no page.
    std::vector<CopcNode> makeTree(uint16_t colorScale)
    {
        return {makeNode(0, 0, 0, 0, 500, colorScale), makeNode(1, 0, 1, 0, 300, 1), makeNode(2, 3, 2, 3, 200, 1)};
    }

    std::string openBroken(const std::string &name, const std::string &bytes)
    {
        const std::string path = writeFile(name, bytes);
        rasm::CopcFile file;
        std::string error;
        CHECK_FALSE(file.open(path, error));
        CHECK(file.getNodes().empty());
        std::filesystem::remove(path);
        return error;
    }
}

TEST_CASE("CopcFile opens a COPC file's tree, and reads each node alone")
{
    // The root's colors are 16 bits, so its children's small values are too.
    const std::vector<CopcNode> tree = makeTree(257);
    const std::string path = writeFile("tree.copc.laz", writeCopc(tree, 7));
    const RemovedFile removed(path);
    rasm::CopcFile file;
    std::string error;
    const bool opened = file.open(path, error);
    CAPTURE(error);
    REQUIRE(opened);
    CHECK(file.getInfo().pointCount == 1000);
    CHECK(file.getInfo().pointFormat == 7);
    CHECK(file.getInfo().hasColors);
    CHECK(file.getInfo().coordinateSystem == WKT);

    const std::vector<rasm::PointCloudNode> &nodes = file.getNodes();
    REQUIRE(nodes.size() == 4);
    CHECK(nodes[0].parent == rasm::POINT_NODE_NONE);
    CHECK(nodes[0].center == CENTER);
    CHECK(nodes[0].halfSize == HALF_SIZE);
    CHECK(nodes[0].geometricError == 2.0f);
    CHECK(nodes[0].children[2] == 1);
    CHECK(nodes[0].children[7] == 2);
    CHECK(nodes[1].pointCount == 300);
    CHECK(nodes[1].geometricError == 0.0f);
    CHECK(nodes[1].spacing == 1.0f);
    // The parent that the file does not name has no points, and refines like any other.
    CHECK(nodes[2].pointCount == 0);
    CHECK(nodes[2].geometricError == 1.0f);
    CHECK(nodes[2].children[5] == 3);
    CHECK(nodes[3].parent == 2);
    CHECK(nodes[3].level == 2);
    CHECK(nodes[3].center == CENTER + glm::dvec3(48.0, 16.0, 48.0));
    for (size_t n = 1; n < nodes.size(); ++n)
    {
        const rasm::PointCloudNode &parent = nodes[nodes[n].parent];
        CHECK(glm::length(nodes[n].boundsCenter - parent.boundsCenter) + nodes[n].boundsRadius <= parent.boundsRadius + 1e-9);
    }

    // From several threads at once, as a viewer's workers do.
    std::vector<rasm::PointCloudData> clouds(nodes.size());
    std::vector<std::thread> threads;
    for (uint32_t n = 0; n < nodes.size(); ++n)
        threads.emplace_back([&file, &clouds, n]()
                             { file.readNode(n, rasm::PointCloudScalar::INTENSITY, clouds[n]); });
    for (std::thread &thread : threads)
        thread.join();
    const size_t sources[] = {0, 1, 0, 2};
    for (const size_t n : {0u, 1u, 3u})
    {
        CAPTURE(n);
        const rasm::PointCloudData &cloud = clouds[n];
        const std::vector<CopcPoint> &points = tree[sources[n]].points;
        CHECK(cloud.error.empty());
        REQUIRE(cloud.positions.size() == points.size());
        REQUIRE(cloud.colors.size() == points.size());
        REQUIRE(cloud.scalars.size() == points.size());
        for (size_t i = 0; i < points.size(); ++i)
        {
            CHECK(glm::length(cloud.positions[i] - (CENTER - HALF_SIZE + 0.01 * glm::dvec3(points[i].steps))) < 1e-6);
            CHECK(cloud.scalars[i] == static_cast<float>(points[i].intensity));
            CHECK(cloud.colors[i] == (static_cast<uint32_t>(points[i].rgb[0] >> 8) | static_cast<uint32_t>(points[i].rgb[1] >> 8) << 8 | static_cast<uint32_t>(points[i].rgb[2] >> 8) << 16 | 0xFF000000u));
            CHECK(glm::all(glm::lessThanEqual(glm::abs(cloud.positions[i] - nodes[n].center), glm::dvec3(nodes[n].halfSize + 0.01))));
        }
    }
    CHECK(clouds[2].positions.empty());
    CHECK(clouds[2].error.empty());
    rasm::PointCloudData cloud;
    CHECK_FALSE(file.readNode(4, rasm::PointCloudScalar::NONE, cloud));
    CHECK_FALSE(cloud.error.empty());
}

TEST_CASE("CopcFile opens a source, asks it for few ranges, and passes on why one failed")
{
    const std::string bytes = writeCopc(makeTree(1), 7);
    uint32_t reads = 0;
    rasm::CopcRange last;
    std::string failure;
    const auto read = [&bytes, &reads, &last, &failure](uint64_t offset, uint64_t size, char *target, std::string &reason)
    {
        ++reads;
        last = {.offset = offset, .size = size};
        CHECK(offset + size <= bytes.size());
        if (!failure.empty())
        {
            reason = failure;
            return false;
        }
        std::memcpy(target, bytes.data() + offset, size);
        return true;
    };
    rasm::CopcFile file;
    std::string error;
    REQUIRE(file.open({.name = "a source", .size = bytes.size(), .read = read}, error));
    CHECK(file.getInfo().pointCount == 1000);
    // The header, the records, the tree's two pages, and the three nodes that say whether the colors are 8 bits.
    CHECK(reads == 7);
    rasm::PointCloudData cloud;
    REQUIRE(file.readNode(0, rasm::PointCloudScalar::NONE, cloud));
    CHECK(cloud.positions.size() == 500);
    CHECK(reads == 8);
    // A program can fetch the same range before.
    CHECK(file.getNodeRange(0).offset == last.offset);
    CHECK(file.getNodeRange(0).size == last.size);
    CHECK(file.getNodeRange(1000000).size == 0);

    failure = "the server is away";
    CHECK_FALSE(file.readNode(0, rasm::PointCloudScalar::NONE, cloud));
    CHECK(cloud.error == failure);
    CHECK_FALSE(file.open({.name = "a source", .size = bytes.size(), .read = read}, error));
    CHECK(error == failure);
}

TEST_CASE("CopcFile does not open without the nodes that say what its colors are")
{
    const std::vector<CopcNode> tree = makeTree(257);
    const std::string bytes = writeCopc(tree, 7);
    uint32_t reads = 0;
    uint32_t failing = 0; // the read that fails
    const auto read = [&bytes, &reads, &failing](uint64_t offset, uint64_t size, char *target, std::string &reason)
    {
        reason = "a try before this one failed"; // no failure while the read says true
        if (++reads == failing)
            return false;
        std::memcpy(target, bytes.data() + offset, size);
        return true;
    };
    for (failing = 0; failing <= 5; ++failing)
    {
        CAPTURE(failing);
        reads = 0;
        rasm::CopcFile file;
        std::string error;
        CHECK(file.open({.name = "a source", .size = bytes.size(), .read = read}, error) == (failing == 0));
        rasm::PointCloudData cloud;
        CHECK(file.getNodes().empty() == (failing != 0));
        if (failing == 0 && file.readNode(0, rasm::PointCloudScalar::NONE, cloud))
            CHECK(cloud.colors[100] == (100u | (300u % 256) << 8 | (500u % 256) << 16 | 0xFF000000u));
    }
}

TEST_CASE("CopcFile takes no memory for what a source only claims to have")
{
    std::string bytes = writeCopc(makeTree(1), 7);
    const auto read = [&bytes](uint64_t offset, uint64_t size, char *target, std::string &reason)
    {
        if (offset + size > bytes.size())
            return false;
        std::memcpy(target, bytes.data() + offset, size);
        (void)reason;
        return true;
    };
    putU64(bytes, INFO + 48, 6ull << 30); // the root page's size
    rasm::CopcFile file;
    std::string error;
    CHECK_FALSE(file.open({.name = "a source", .size = 1ull << 42, .read = read}, error));
    CHECK(error == "a page of its COPC hierarchy is not in the file");
}

TEST_CASE("CopcFile reads the pages of the tree that lie together at once")
{
    // The root's page names a page for each of its eight children, one after another in the file.
    std::vector<CopcNode> tree = {makeNode(0, 0, 0, 0, 100, 1)};
    for (int32_t c = 0; c < 8; ++c)
        tree.push_back(makeNode(1, c & 1, c >> 1 & 1, c >> 2, 50, 1));
    std::string bytes = writeCopc(tree, 7);
    uint64_t page = 0;
    std::memcpy(&page, bytes.data() + INFO + 40, 8);
    const std::string entries = bytes.substr(page, 8 * 32); // the root's, and the first seven children's
    const uint64_t children = bytes.size();
    bytes += entries.substr(32) + bytes.substr(page - 32, 32);
    putU64(bytes, INFO + 40, bytes.size());
    putU64(bytes, INFO + 48, 9 * 32);
    bytes += entries.substr(0, 32);
    for (int32_t c = 0; c < 8; ++c)
        putEntry(bytes, bytes.size(), tree[static_cast<size_t>(c) + 1].key, children + 32 * static_cast<uint64_t>(c), 32, -1);
    uint32_t pageReads = 0;
    const auto read = [&bytes, &pageReads, children](uint64_t offset, uint64_t size, char *target, std::string &)
    {
        pageReads += offset >= children ? 1 : 0;
        std::memcpy(target, bytes.data() + offset, size);
        return true;
    };
    rasm::CopcFile file;
    std::string error;
    const bool opened = file.open({.name = "a source", .size = bytes.size(), .read = read}, error);
    CAPTURE(error);
    REQUIRE(opened);
    CHECK(file.getNodes().size() == 9);
    CHECK(pageReads == 2);
}

TEST_CASE("CopcFile takes 8-bit colors as they are, and a format without colors")
{
    const std::vector<CopcNode> tree = makeTree(1);
    for (const uint32_t format : {6u, 7u})
    {
        CAPTURE(format);
        const std::string path = writeFile("narrow.copc.laz", writeCopc(tree, format));
        const RemovedFile removed(path);
        rasm::CopcFile file;
        std::string error;
        REQUIRE(file.open(path, error));
        CHECK(file.getInfo().hasColors == (format == 7));
        rasm::PointCloudData cloud;
        REQUIRE(file.readNode(0, rasm::PointCloudScalar::NONE, cloud));
        CHECK(cloud.positions.size() == 500);
        CHECK(cloud.scalars.empty());
        CHECK(cloud.colors.size() == (format == 7 ? 500 : 0));
        if (format == 7)
            CHECK(cloud.colors[100] == (100u | (300u % 256) << 8 | (500u % 256) << 16 | 0xFF000000u));
    }
}

TEST_CASE("CopcFile refuses a file that is not COPC, and a broken one")
{
    rasm::CopcFile file;
    std::string error;
    CHECK_FALSE(file.open((std::filesystem::temp_directory_path() / "rasm_missing.copc.laz").string(), error));
    CHECK(error == "it cannot be read");
    CHECK(openBroken("short.laz", "LASF") == "it is not a COPC file");
    CHECK(openBroken("plain.laz", writeLaz(makeNode(0, 0, 0, 0, 100, 1), 7)) == "it is not a COPC file");

    const std::string good = writeCopc(makeTree(1), 7);
    uint64_t first = 0;
    std::memcpy(&first, good.data() + INFO + 40, 8);

    std::string bytes = good;
    putU64(bytes, 247, 999);
    CHECK(openBroken("count.laz", bytes) == "its COPC hierarchy has 1000 points and its header 999");
    bytes = good;
    putF64(bytes, INFO + 24, 0.0);
    CHECK(openBroken("cube.laz", bytes) == "its COPC or LASzip record is broken");
    bytes = good;
    putU64(bytes, INFO + 40, good.size());
    CHECK(openBroken("page.laz", bytes) == "a page of its COPC hierarchy is not in the file");
    // A page that names itself.
    bytes = good;
    putU64(bytes, first + 2 * 32 + 16, first);
    putI32(bytes, first + 2 * 32 + 24, 96);
    CHECK(openBroken("loop.laz", bytes) == "a page of its COPC hierarchy is not in the file");
    bytes = good;
    putI32(bytes, first + 32 + 4, 2); // x = 2 at level 1
    CHECK(openBroken("key.laz", bytes) == "its COPC hierarchy has a broken entry");
    bytes = good;
    putU64(bytes, first + 32 + 16, good.size() - 1); // a chunk past the end
    CHECK(openBroken("chunk.laz", bytes) == "its COPC hierarchy has a broken entry");
    bytes = good;
    for (int k = 0; k < 4; ++k)
        putI32(bytes, first + 32 + 4 * static_cast<size_t>(k), 0); // the root again
    CHECK(openBroken("twice.laz", bytes) == "its COPC hierarchy names a node twice");

    bytes = good;
    putI32(bytes, first + 32 + 28, 1 << 30); // more points than a node can have
    CHECK(openBroken("large.laz", bytes) == "its COPC hierarchy has a broken entry");
    bytes = good;
    putU16(bytes, INFO + 160 + RECORD_HEADER + 32, 3); // LASzip's items: one more than the format has
    CHECK(openBroken("items.laz", bytes) == "its COPC or LASzip record is broken");
    bytes = good;
    putF64(bytes, 131, std::numeric_limits<double>::infinity());
    CHECK(openBroken("scale.laz", bytes) == "its scale or its offset is not a number");
    // An extended record whose length leads back to itself: the file opens, and reading its records ends.
    bytes = good;
    putU64(bytes, 235, good.size());
    putU32(bytes, 243, 0xFFFFFFFFu);
    bytes.resize(good.size() + 60, '\0');
    putU64(bytes, good.size() + 20, 0ull - 60);
    const std::string loop = writeFile("records.copc.laz", bytes);
    {
        const RemovedFile removed(loop);
        rasm::CopcFile looped;
        CHECK(looped.open(loop, error));
    }

    // The sizes of a node's layers, which LASzip adds in 32 bits, must fit in its chunk.
    bytes = good;
    uint64_t chunk = 0;
    std::memcpy(&chunk, good.data() + first + 16, 8);
    putU32(bytes, chunk + 36 + 4, 32);
    putU32(bytes, chunk + 36 + 8, 0xFFFFFFF0u);
    const std::string layers = writeFile("layers.copc.laz", bytes);
    {
        const RemovedFile removed(layers);
        rasm::CopcFile layered;
        REQUIRE(layered.open(layers, error));
        rasm::PointCloudData damaged;
        CHECK_FALSE(layered.readNode(0, rasm::PointCloudScalar::NONE, damaged));
        CHECK(damaged.error == "its points are damaged");
    }

    // A node whose bytes are cut fails alone.
    bytes = good;
    putI32(bytes, first + 32 + 24, 40);
    const std::string path = writeFile("cutnode.copc.laz", bytes);
    const RemovedFile removed(path);
    rasm::CopcFile cut;
    REQUIRE(cut.open(path, error));
    rasm::PointCloudData cloud;
    CHECK_FALSE(cut.readNode(1, rasm::PointCloudScalar::NONE, cloud));
    CHECK(cloud.error == "its points are damaged");
    CHECK(cloud.positions.empty());
    CHECK(cut.readNode(0, rasm::PointCloudScalar::NONE, cloud));
    CHECK(cloud.positions.size() == 500);
}
