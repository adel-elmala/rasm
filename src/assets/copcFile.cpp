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
        // Pages of the hierarchy this close are read together, up to about this many bytes.
        constexpr uint64_t PAGE_GAP = 64 << 10;
        constexpr uint64_t PAGES_BYTES = 16 << 20;
        // Also far above what programs write: a source's size is only a claim, so it limits no memory.
        constexpr uint64_t MAX_PAGE_BYTES = 256 << 20;
        constexpr uint64_t MAX_RECORDS_BYTES = 64 << 20;
        constexpr int32_t MAX_NODE_BYTES = 256 << 20;
        constexpr uint32_t MAX_LEVEL = 19; // its keys fit packKey
        // Far above what programs write (about 100 000 at most). LASzip packs equal points into almost nothing, so without a
        // limit a small file could ask for all of the memory.
        constexpr int32_t MAX_NODE_POINTS = 1 << 22;
        // The points read to learn whether the colors are 8 or 16 bits.
        constexpr size_t COLOR_SAMPLE = 100000;
        constexpr uint32_t COLOR_SAMPLE_NODES = 100;
    }

    struct CopcFile::Impl
    {
        CopcSource source;
        LasHeader header;
        LasPointLayout layout;
        std::vector<uint8_t> laszip;
        bool wideColors = false;
        CopcInfo info;
        std::vector<PointCloudNode> nodes;
        std::vector<CopcEntry> entries; // the nodes', by index

        bool readPage(const uint8_t *bytes, uint64_t size, std::unordered_set<uint64_t> &keys, std::vector<CopcPage> &nextPages, uint64_t &pointTotal, uint64_t &named, std::string &error);
        bool readHierarchy(uint64_t offset, uint64_t size, std::string &error);
        void makeNodes(const glm::dvec3 &center, double halfSize, double spacing);
        bool decode(uint32_t node, const PointCloudLoadOptions &options, PointCloudData &cloud, std::vector<uint16_t> &rgb16, bool &damaged, std::string &error) const;
        bool open(CopcSource newSource, std::string &error);
    };

    namespace
    {
        uint64_t packKey(uint32_t level, const glm::uvec3 &key)
        {
            return static_cast<uint64_t>(level) << 57 | static_cast<uint64_t>(key.x) << 38 | static_cast<uint64_t>(key.y) << 19 | static_cast<uint64_t>(key.z);
        }

        bool isPageBefore(const CopcPage &a, const CopcPage &b)
        {
            return a.offset < b.offset;
        }

        // The file stays open for as long as the source.
        bool openFile(const std::string &path, CopcSource &source)
        {
            struct OpenFile
            {
                std::mutex mutex;
                std::ifstream stream;
            };
            const auto file = std::make_shared<OpenFile>();
            file->stream.open(pathFromUtf8(path), std::ios::binary | std::ios::ate);
            if (!file->stream)
                return false;
            source.name = path;
            source.size = static_cast<uint64_t>(file->stream.tellg());
            source.read = [file](uint64_t offset, uint64_t size, char *bytes, std::string &)
            {
                const std::lock_guard<std::mutex> lock(file->mutex);
                file->stream.clear();
                file->stream.seekg(static_cast<std::streamoff>(offset));
                return static_cast<bool>(file->stream.read(bytes, static_cast<std::streamsize>(size)));
            };
            return true;
        }

        // reason, or the source's own when it gave one.
        bool failRead(std::string &error, const char *reason)
        {
            if (error.empty())
                error = reason;
            return false;
        }

        bool isBefore(const CopcEntry &a, const CopcEntry &b)
        {
            return packKey(a.level, a.key) < packKey(b.level, b.key);
        }

    }

    // A page's entries, and the pages it names.
    bool CopcFile::Impl::readPage(const uint8_t *bytes, uint64_t size, std::unordered_set<uint64_t> &keys, std::vector<CopcPage> &nextPages, uint64_t &pointTotal, uint64_t &named,
                                  std::string &error)
    {
        const uint64_t fileSize = source.size;
        for (size_t at = 0; at < size; at += COPC_ENTRY_BYTES)
        {
            const uint8_t *entry = bytes + at;
            const int32_t level = readI32(entry);
            const glm::ivec3 key(readI32(entry + 4), readI32(entry + 8), readI32(entry + 12));
            const uint64_t entryOffset = readU64(entry + 16);
            const int32_t entryBytes = readI32(entry + 24);
            const int32_t points = readI32(entry + 28);
            ++named;
            if (points == 0)
                continue; // made below when it has children
            const bool isKey = level >= 0 && level <= static_cast<int32_t>(MAX_LEVEL) && std::min({key.x, key.y, key.z}) >= 0 && std::max({key.x, key.y, key.z}) < 1 << level;
            if (!isKey || entryBytes <= 0 || entryBytes > MAX_NODE_BYTES || points < -1 || points > MAX_NODE_POINTS || entryOffset > fileSize || static_cast<uint64_t>(entryBytes) > fileSize - entryOffset)
            {
                error = "its COPC hierarchy has a broken entry";
                return false;
            }
            if (points == -1)
            {
                nextPages.push_back({.offset = entryOffset, .bytes = static_cast<uint64_t>(entryBytes)});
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
        return true;
    }

    // The entries of every page of the hierarchy, and the ancestors that no page names.
    bool CopcFile::Impl::readHierarchy(uint64_t offset, uint64_t size, std::string &error)
    {
        std::vector<CopcPage> pages = {{.offset = offset, .bytes = size}};
        std::vector<CopcPage> nextPages; // the ones these name
        std::unordered_set<uint64_t> seen;
        std::unordered_set<uint64_t> keys;
        uint64_t readTotal = 0;
        uint64_t pointTotal = 0;
        uint64_t named = 0;
        const uint64_t fileSize = source.size;
        for (; !pages.empty(); pages.swap(nextPages), nextPages.clear())
        {
            std::sort(pages.begin(), pages.end(), isPageBefore);
            // The ones that lie close together in one read: a large file has hundreds, and from the web each read takes a while.
            for (size_t first = 0; first < pages.size();)
            {
                const uint64_t start = pages[first].offset;
                uint64_t end = start;
                size_t last = first;
                for (; last < pages.size() && (last == first || (pages[last].offset <= end + PAGE_GAP && pages[last].offset - start < PAGES_BYTES)); ++last)
                {
                    const CopcPage &page = pages[last];
                    readTotal += page.bytes;
                    // A page is read once, and the pages together are no larger than the file: a broken one cannot loop.
                    if (page.offset > fileSize || page.bytes > fileSize - page.offset || page.bytes % COPC_ENTRY_BYTES != 0 || page.bytes > MAX_PAGE_BYTES || readTotal > fileSize || !seen.insert(page.offset).second)
                    {
                        error = "a page of its COPC hierarchy is not in the file";
                        return false;
                    }
                    end = std::max(end, page.offset + page.bytes);
                }
                std::vector<uint8_t> bytes(end - start);
                if (!bytes.empty() && !source.read(start, bytes.size(), reinterpret_cast<char *>(bytes.data()), error))
                    return failRead(error, "its COPC hierarchy cannot be read");
                for (; first < last; ++first)
                {
                    if (!readPage(bytes.data() + (pages[first].offset - start), pages[first].bytes, keys, nextPages, pointTotal, named, error))
                        return false;
                }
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

    bool CopcFile::Impl::decode(uint32_t node, const PointCloudLoadOptions &options, PointCloudData &cloud, std::vector<uint16_t> &rgb16, bool &damaged, std::string &error) const
    {
        damaged = false; // else its bytes did not come
        const CopcEntry &entry = entries[node];
        if (entry.points == 0)
            return true;
        size_t chunk = 0;
        std::string bytes = makeLazChunkFile(header, laszip, entry.points, entry.bytes, chunk);
        if (!source.read(entry.offset, entry.bytes, bytes.data() + chunk, error))
            return failRead(error, "its points cannot be read");
        damaged = true;
        if (!areLazLayersValid(reinterpret_cast<const uint8_t *>(bytes.data()) + chunk, entry.bytes, header))
        {
            error = "its points are damaged";
            return false;
        }
        std::istringstream stream(std::move(bytes), std::ios::binary);
        return readLazPoints(stream, header, layout, options, entry.points, cloud, rgb16, error);
    }

    bool CopcFile::Impl::open(CopcSource newSource, std::string &error)
    {
        source = std::move(newSource);
        std::string headerBytes(LAS_HEADER_14, '\0');
        if (source.size < LAS_HEADER_14 || !source.read(0, LAS_HEADER_14, headerBytes.data(), error))
            return failRead(error, "it is not a COPC file");
        if (!parseLasHeader(reinterpret_cast<const uint8_t *>(headerBytes.data()), headerBytes.size(), header, error))
            return false;
        LasRecords records;
        bool failed = false;
        const LasReader read = [this, &failed, &error](uint64_t offset, uint64_t size, void *bytes)
        {
            failed = failed || !source.read(offset, size, static_cast<char *>(bytes), error);
            return !failed;
        };
        if (header.pointOffset <= std::min(source.size, MAX_RECORDS_BYTES))
            readLasRecords(read, source.size, header, records);
        if (failed)
            return failRead(error, "its records cannot be read");
        error.clear();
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
        if (!isLaszipRecordValid(laszip, header) || !isLazLayered(laszip) || !isCube || !(static_cast<float>(spacing) > 0.0f) || !std::isfinite(static_cast<float>(spacing)))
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
            bool damaged = false; // one node: the rest of the file still opens
            std::string reason;
            if (!decode(n, {.scalar = PointCloudScalar::NONE}, cloud, rgb16, damaged, reason) && !damaged)
            {
                error = reason;
                return false;
            }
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
        impl = std::make_unique<Impl>();
        CopcSource source;
        if (openFile(path, source))
            return open(std::move(source), error);
        error = "it cannot be read";
        return false;
    }

    bool CopcFile::open(CopcSource source, std::string &error)
    {
        ZoneScoped;
        error.clear();
        impl = std::make_unique<Impl>();
        if (impl->open(std::move(source), error))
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

    CopcRange CopcFile::getNodeRange(uint32_t node) const
    {
        if (node >= impl->entries.size() || impl->entries[node].points == 0)
            return {};
        return {.offset = impl->entries[node].offset, .size = impl->entries[node].bytes};
    }

    bool CopcFile::readNode(uint32_t node, PointCloudScalar scalar, PointCloudData &cloud) const
    {
        return readNode(node, PointCloudLoadOptions{.scalar = scalar}, cloud);
    }

    bool CopcFile::readNode(uint32_t node, const PointCloudLoadOptions &options, PointCloudData &cloud) const
    {
        ZoneScoped;
        cloud = {};
        std::vector<uint16_t> rgb16;
        bool damaged = false;
        std::string error = node < impl->nodes.size() ? "" : "the file has no such node";
        if (!error.empty() || !impl->decode(node, options, cloud, rgb16, damaged, error))
        {
            spdlog::error("CopcFile::readNode: node {} of '{}' was not read: {}.", node, impl->source.name, error);
            cloud = {};
            cloud.error = error;
            return false;
        }
        packLasColors(cloud, rgb16, impl->wideColors);
        cloud.pointCount = cloud.positions.size();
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
