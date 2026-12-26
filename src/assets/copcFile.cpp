#include "rasm/copcFile.h"
#include "assets/lasFormat.h"
#include "platform/paths.h"

#include "spdlog/spdlog.h"
#include "tracy/Tracy.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <mutex>
#include <sstream>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace rasm
{
    namespace
    {
        // A node of the tree as the hierarchy names it, and where its points are in the file.
        struct CopcEntry
        {
            uint32_t level = 0;
            glm::uvec3 key = glm::uvec3(0);
            uint64_t offset = 0;
            uint32_t bytes = 0;
            uint32_t points = 0;
        };

        struct CopcPage
        {
            uint64_t offset = 0;
            uint64_t bytes = 0;
        };

        constexpr size_t COPC_INFO_BYTES = 160;
        constexpr size_t COPC_ENTRY_BYTES = 32;
        constexpr uint32_t MAX_LEVEL = 19; // its keys fit packKey
        // Far above what programs write (about 100 000 at most). LASzip packs equal points into almost nothing, so without a
        // limit a small file could ask for all of the memory.
        constexpr int32_t MAX_NODE_POINTS = 1 << 22;
        // LASzip's record: the compressor and the points per chunk, in bytes from the record's start.
        constexpr size_t LASZIP_COMPRESSOR = LAS_VLR_HEADER;
        constexpr size_t LASZIP_CHUNK_SIZE = LAS_VLR_HEADER + 12;
        constexpr uint16_t LAYERED_CHUNKED = 3;
        // The points read to learn whether the colors are 8 or 16 bits.
        constexpr size_t COLOR_SAMPLE = 100000;
        constexpr uint32_t COLOR_SAMPLE_NODES = 100;
    }

    struct CopcFile::Impl
    {
        std::string path;
        mutable std::mutex mutex; // file
        mutable std::ifstream file;
        uint64_t fileSize = 0;
        LasHeader header;
        LasPointLayout layout;
        std::string headerBytes;
        std::vector<uint8_t> laszip;
        bool wideColors = false;
        CopcInfo info;
        std::vector<PointCloudNode> nodes;
        std::vector<CopcEntry> entries; // the nodes', by index

        bool readBytes(uint64_t offset, uint64_t size, char *bytes) const;
        bool readHierarchy(uint64_t offset, uint64_t size, std::string &error);
        void makeNodes(const glm::dvec3 &center, double halfSize, double spacing);
        bool decode(uint32_t node, PointCloudScalar scalar, PointCloudData &cloud, std::vector<uint16_t> &rgb16, std::string &error) const;
        bool open(const std::string &filePath, std::string &error);
    };

    namespace
    {
        uint64_t packKey(uint32_t level, const glm::uvec3 &key)
        {
            return static_cast<uint64_t>(level) << 57 | static_cast<uint64_t>(key.x) << 38 | static_cast<uint64_t>(key.y) << 19 | static_cast<uint64_t>(key.z);
        }

        bool isBefore(const CopcEntry &a, const CopcEntry &b)
        {
            return packKey(a.level, a.key) < packKey(b.level, b.key);
        }

        void writeBytes(std::string &bytes, size_t at, const void *value, size_t size)
        {
            std::memcpy(bytes.data() + at, value, size);
        }
    }

    bool CopcFile::Impl::readBytes(uint64_t offset, uint64_t size, char *bytes) const
    {
        const std::lock_guard<std::mutex> lock(mutex);
        file.clear();
        file.seekg(static_cast<std::streamoff>(offset));
        return static_cast<bool>(file.read(bytes, static_cast<std::streamsize>(size)));
    }

    // The entries of every page of the hierarchy, and the ancestors that no page names.
    bool CopcFile::Impl::readHierarchy(uint64_t offset, uint64_t size, std::string &error)
    {
        std::vector<CopcPage> pages = {{.offset = offset, .bytes = size}};
        std::unordered_set<uint64_t> seen;
        std::unordered_set<uint64_t> keys;
        uint64_t readTotal = 0;
        uint64_t pointTotal = 0;
        uint64_t named = 0;
        while (!pages.empty())
        {
            const CopcPage page = pages.back();
            pages.pop_back();
            readTotal += page.bytes;
            // A page is read once, and the pages together are no larger than the file: a broken one cannot loop.
            if (page.offset > fileSize || page.bytes > fileSize - page.offset || page.bytes % COPC_ENTRY_BYTES != 0 || readTotal > fileSize || !seen.insert(page.offset).second)
            {
                error = "a page of its COPC hierarchy is not in the file";
                return false;
            }
            std::vector<uint8_t> bytes(page.bytes);
            if (!bytes.empty() && !readBytes(page.offset, page.bytes, reinterpret_cast<char *>(bytes.data())))
            {
                error = "its COPC hierarchy cannot be read";
                return false;
            }
            for (size_t at = 0; at < bytes.size(); at += COPC_ENTRY_BYTES)
            {
                const uint8_t *entry = bytes.data() + at;
                const int32_t level = readI32(entry);
                const glm::ivec3 key(readI32(entry + 4), readI32(entry + 8), readI32(entry + 12));
                const uint64_t entryOffset = readU64(entry + 16);
                const int32_t entryBytes = readI32(entry + 24);
                const int32_t points = readI32(entry + 28);
                ++named;
                if (points == 0)
                    continue; // made below when it has children
                const bool isKey = level >= 0 && level <= static_cast<int32_t>(MAX_LEVEL) && std::min({key.x, key.y, key.z}) >= 0 && std::max({key.x, key.y, key.z}) < 1 << level;
                if (!isKey || entryBytes <= 0 || points < -1 || points > MAX_NODE_POINTS || entryOffset > fileSize || static_cast<uint64_t>(entryBytes) > fileSize - entryOffset)
                {
                    error = "its COPC hierarchy has a broken entry";
                    return false;
                }
                if (points == -1)
                {
                    pages.push_back({.offset = entryOffset, .bytes = static_cast<uint64_t>(entryBytes)});
                    continue;
                }
                const CopcEntry made = {.level = static_cast<uint32_t>(level), .key = glm::uvec3(key), .offset = entryOffset, .bytes = static_cast<uint32_t>(entryBytes), .points = static_cast<uint32_t>(points)};
                if (!keys.insert(packKey(made.level, made.key)).second)
                {
                    error = "its COPC hierarchy names a node twice";
                    return false;
                }
                entries.push_back(made);
                pointTotal += made.points;
            }
        }
        // A program that rewrote the file and kept the record would leave a tree of other points.
        if (pointTotal != header.pointCount || pointTotal == 0)
        {
            error = pointTotal == 0 ? "it has no points" : "its COPC hierarchy has " + std::to_string(pointTotal) + " points and its header " + std::to_string(header.pointCount);
            return false;
        }
        for (size_t e = 0; e < entries.size(); ++e) // entries grows
        {
            const CopcEntry parent = {.level = entries[e].level - 1, .key = entries[e].key / 2u};
            if (entries[e].level > 0 && keys.insert(packKey(parent.level, parent.key)).second)
                entries.push_back(parent);
        }
        // A program names the empty nodes on the way to its points; one that names almost none is not a tree of them.
        if (entries.size() > 2 * named + 1000)
        {
            error = "its COPC hierarchy misses most of its nodes";
            return false;
        }
        std::sort(entries.begin(), entries.end(), isBefore);
        return true;
    }

    void CopcFile::Impl::makeNodes(const glm::dvec3 &center, double halfSize, double spacing)
    {
        std::unordered_map<uint64_t, uint32_t> indices;
        nodes.resize(entries.size());
        for (uint32_t n = 0; n < nodes.size(); ++n)
        {
            const CopcEntry &entry = entries[n];
            PointCloudNode &node = nodes[n];
            indices.emplace(packKey(entry.level, entry.key), n);
            node.level = entry.level;
            node.pointCount = entry.points;
            node.halfSize = std::ldexp(halfSize, -static_cast<int>(entry.level));
            node.center = center - halfSize + (2.0 * glm::dvec3(entry.key) + 1.0) * node.halfSize;
            node.spacing = static_cast<float>(std::ldexp(spacing, -static_cast<int>(entry.level)));
            // Its cube without the parts the file's bounds leave empty.
            glm::dvec3 low = glm::max(node.center - node.halfSize, info.boundsMin);
            glm::dvec3 high = glm::min(node.center + node.halfSize, info.boundsMax);
            if (!(low.x <= high.x && low.y <= high.y && low.z <= high.z))
            {
                low = node.center - node.halfSize;
                high = node.center + node.halfSize;
            }
            node.boundsCenter = 0.5 * (low + high);
            node.boundsRadius = 0.5 * glm::length(high - low);
            if (entry.level == 0)
                continue;
            node.parent = indices.at(packKey(entry.level - 1, entry.key / 2u));
            PointCloudNode &parent = nodes[node.parent];
            parent.children[(entry.key.x & 1u) | (entry.key.y & 1u) << 1 | (entry.key.z & 1u) << 2] = n;
            parent.geometricError = parent.spacing;
        }
        // A child's sphere lies inside its parent's.
        for (size_t n = nodes.size(); n-- > 1;)
        {
            PointCloudNode &parent = nodes[nodes[n].parent];
            parent.boundsRadius = std::max(parent.boundsRadius, glm::length(nodes[n].boundsCenter - parent.boundsCenter) + nodes[n].boundsRadius);
        }
    }

    // LASzip reads whole files, so the node's chunk becomes one: the header with the node's count, LASzip's record with
    // the count as its chunk size, the place of the chunk table, and the chunk.
    bool CopcFile::Impl::decode(uint32_t node, PointCloudScalar scalar, PointCloudData &cloud, std::vector<uint16_t> &rgb16, std::string &error) const
    {
        const CopcEntry &entry = entries[node];
        if (entry.points == 0)
            return true;
        const auto headerSize = static_cast<uint16_t>(LAS_HEADER_14);
        const auto pointOffset = static_cast<uint32_t>(LAS_HEADER_14 + laszip.size());
        const uint32_t vlrCount = 1;
        const uint64_t points = entry.points;
        // LASzip takes a table right where the points start as "there is none".
        const auto noTable = static_cast<int64_t>(pointOffset);
        const size_t chunk = pointOffset + sizeof(noTable);
        std::string bytes(chunk + entry.bytes, '\0');
        writeBytes(bytes, 0, headerBytes.data(), LAS_HEADER_14);
        writeBytes(bytes, 94, &headerSize, sizeof(headerSize));
        writeBytes(bytes, 96, &pointOffset, sizeof(pointOffset));
        writeBytes(bytes, 100, &vlrCount, sizeof(vlrCount));
        std::fill_n(bytes.begin() + 107, 24, '\0'); // the legacy counts
        std::fill_n(bytes.begin() + 227, 20, '\0'); // waveforms and extended records
        writeBytes(bytes, 247, &points, sizeof(points));
        writeBytes(bytes, LAS_HEADER_14, laszip.data(), laszip.size());
        writeBytes(bytes, LAS_HEADER_14 + LASZIP_CHUNK_SIZE, &entry.points, sizeof(entry.points));
        writeBytes(bytes, pointOffset, &noTable, sizeof(noTable));
        if (!readBytes(entry.offset, entry.bytes, bytes.data() + chunk))
        {
            error = "its points cannot be read";
            return false;
        }
        if (!areLazLayersValid(reinterpret_cast<const uint8_t *>(bytes.data()) + chunk, entry.bytes, header))
        {
            error = "its points are damaged";
            return false;
        }
        std::istringstream stream(std::move(bytes), std::ios::binary);
        return readLazPoints(stream, header, layout, {.scalar = scalar}, points, cloud, rgb16, error);
    }

    bool CopcFile::Impl::open(const std::string &filePath, std::string &error)
    {
        path = filePath;
        file.open(pathFromUtf8(path), std::ios::binary | std::ios::ate);
        if (!file)
        {
            error = "it cannot be read";
            return false;
        }
        fileSize = static_cast<uint64_t>(file.tellg());
        headerBytes.resize(LAS_HEADER_14);
        if (fileSize < LAS_HEADER_14 || !readBytes(0, LAS_HEADER_14, headerBytes.data()))
        {
            error = "it is not a COPC file";
            return false;
        }
        if (!parseLasHeader(reinterpret_cast<const uint8_t *>(headerBytes.data()), headerBytes.size(), header, error))
            return false;
        LasRecords records;
        if (header.pointOffset <= fileSize)
            readLasRecords(file, header, records);
        if (records.copcInfo.size() < COPC_INFO_BYTES || header.versionMinor != 4 || header.format < 6 || header.format > 8)
        {
            error = "it is not a COPC file";
            return false;
        }
        laszip = std::move(records.laszip);
        const uint8_t *copc = records.copcInfo.data();
        const glm::dvec3 center = readDvec3(copc, 8);
        const double halfSize = readF64(copc + 24);
        const double spacing = readF64(copc + 32);
        const bool isCube = std::isfinite(center.x + center.y + center.z) && std::isfinite(halfSize) && halfSize > 0.0;
        if (!isLaszipRecordValid(laszip, header) || readU16(laszip.data() + LASZIP_COMPRESSOR) != LAYERED_CHUNKED || !isCube || !(static_cast<float>(spacing) > 0.0f) || !std::isfinite(static_cast<float>(spacing)))
        {
            error = "its COPC or LASzip record is broken";
            return false;
        }
        getLasPointLayout(header.format, layout);
        info = {.boundsMin = header.boundsMin,
                .boundsMax = header.boundsMax,
                .coordinateSystem = std::move(records.coordinateSystem),
                .pointCount = header.pointCount,
                .pointFormat = header.format,
                .hasColors = layout.rgb >= 0};
        if (!readHierarchy(readU64(copc + 40), readU64(copc + 48), error))
            return false;
        makeNodes(center, halfSize, spacing);
        // Whether a file's colors are 8 or 16 bits is one answer for all its nodes, or two neighbours would differ.
        PointCloudData cloud;
        std::vector<uint16_t> rgb16;
        const auto sampled = info.hasColors ? std::min(static_cast<uint32_t>(nodes.size()), COLOR_SAMPLE_NODES) : 0u;
        for (uint32_t n = 0; n < sampled && !wideColors && cloud.positions.size() < COLOR_SAMPLE; ++n)
        {
            std::string damaged; // one node: the rest of the file still opens
            decode(n, PointCloudScalar::NONE, cloud, rgb16, damaged);
            wideColors = hasWideColors(rgb16);
        }
        return true;
    }

    CopcFile::CopcFile() : impl(std::make_unique<Impl>())
    {
    }

    CopcFile::~CopcFile() = default;

    bool CopcFile::open(const std::string &path, std::string &error)
    {
        ZoneScoped;
        error.clear();
        impl = std::make_unique<Impl>();
        if (impl->open(path, error))
            return true;
        impl = std::make_unique<Impl>();
        return false;
    }

    const CopcInfo &CopcFile::getInfo() const
    {
        return impl->info;
    }

    const std::vector<PointCloudNode> &CopcFile::getNodes() const
    {
        return impl->nodes;
    }

    bool CopcFile::readNode(uint32_t node, PointCloudScalar scalar, PointCloudData &cloud) const
    {
        ZoneScoped;
        cloud = {};
        std::vector<uint16_t> rgb16;
        std::string error = node < impl->nodes.size() ? "" : "the file has no such node";
        if (!error.empty() || !impl->decode(node, scalar, cloud, rgb16, error))
        {
            spdlog::error("CopcFile::readNode: node {} of '{}' was not read: {}.", node, impl->path, error);
            cloud = {};
            cloud.error = error;
            return false;
        }
        packLasColors(cloud, rgb16, impl->wideColors);
        cloud.pointFormat = impl->header.format;
        cloud.versionMinor = impl->header.versionMinor;
        cloud.compressed = true;
        cloud.boundsMin = cloud.positions.empty() ? glm::dvec3(0.0) : cloud.positions[0];
        cloud.boundsMax = cloud.boundsMin;
        for (const glm::dvec3 &position : cloud.positions)
        {
            cloud.boundsMin = glm::min(cloud.boundsMin, position);
            cloud.boundsMax = glm::max(cloud.boundsMax, position);
        }
        return true;
    }
}
