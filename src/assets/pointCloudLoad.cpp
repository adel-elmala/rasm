#include "assets/lasFormat.h"
#include "platform/paths.h"

#include "spdlog/spdlog.h"
#include "tracy/Tracy.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace rasm
{
    namespace
    {
        constexpr uint64_t BYTES_PER_READ = 16ull << 20;
    }

    namespace
    {
        bool readLasPoints(std::ifstream &file, const LasHeader &header, const LasPointLayout &layout, const PointCloudLoadOptions &options, PointCloudData &cloud, std::vector<uint16_t> &rgb16,
                           std::string &error)
        {
            file.seekg(header.pointOffset);
            const auto perRead = static_cast<uint32_t>(std::max<uint64_t>(1, BYTES_PER_READ / header.recordLength));
            std::vector<uint8_t> block(static_cast<size_t>(perRead) * header.recordLength);
            for (uint64_t done = 0; done < header.pointCount;)
            {
                const auto records = static_cast<uint32_t>(std::min<uint64_t>(perRead, header.pointCount - done));
                if (!file.read(reinterpret_cast<char *>(block.data()), static_cast<std::streamsize>(records) * header.recordLength))
                {
                    error = "it ends after " + std::to_string(done) + " of its " + std::to_string(header.pointCount) + " points";
                    return false;
                }
                for (uint32_t r = 0; r < records; ++r)
                {
                    const uint8_t *record = block.data() + static_cast<size_t>(r) * header.recordLength;
                    const glm::dvec3 stored = glm::dvec3(readI32(record), readI32(record + 4), readI32(record + 8)) * header.scale + header.offset;
                    const uint32_t returnNumber = layout.extended ? record[14] & 0x0Fu : record[14] & 0x07u;
                    const uint32_t classification = layout.extended ? record[16] : record[15] & 0x1Fu;
                    const double gpsTime = layout.gpsTime >= 0 ? readF64(record + layout.gpsTime) : 0.0;
                    uint16_t rgb[3] = {};
                    if (layout.rgb >= 0)
                    {
                        for (uint32_t c = 0; c < 3; ++c)
                            rgb[c] = readU16(record + layout.rgb + static_cast<size_t>(2 * c));
                    }
                    addLasPoint(cloud, rgb16, options, stored, readU16(record + 12), classification, gpsTime, returnNumber, layout.rgb >= 0 ? rgb : nullptr);
                }
                done += records;
            }
            return true;
        }

        // A layered file's points, chunk after chunk.
        bool readLayeredPoints(std::ifstream &file, const LasHeader &header, const LasRecords &records, const LasPointLayout &layout, const PointCloudLoadOptions &options, PointCloudData &cloud,
                               std::vector<uint16_t> &rgb16, std::string &error)
        {
            std::vector<LazChunkPlace> chunks;
            if (!findLazChunks(file, header, records.laszip, nullptr, chunks, error))
                return false;
            for (const LazChunkPlace &chunk : chunks)
            {
                std::string laz;
                if (!readLazChunk(file, header, records.laszip, chunk, laz, error))
                    return false;
                std::istringstream stream(std::move(laz), std::ios::binary);
                if (!readLazPoints(stream, header, layout, options, chunk.points, cloud, rgb16, error))
                    return false;
            }
            return true;
        }

        bool readPoints(std::ifstream &file, const LasHeader &header, const LasRecords &records, const LasPointLayout &layout, const PointCloudLoadOptions &options, PointCloudData &cloud,
                        std::vector<uint16_t> &rgb16, std::string &error)
        {
            if (!header.compressed)
                return readLasPoints(file, header, layout, options, cloud, rgb16, error);
            return isLazLayered(records.laszip) ? readLayeredPoints(file, header, records, layout, options, cloud, rgb16, error)
                                                : readLazPoints(file, header, layout, options, header.pointCount, cloud, rgb16, error);
        }
    }

    bool AssetLoader::loadPointCloud(const std::string &path, PointCloudData &cloud, const PointCloudLoadOptions &options)
    {
        return readPointCloudFile(resolveAssetPath(path), cloud, options);
    }

    bool readPointCloudFile(const std::string &path, PointCloudData &cloud, const PointCloudLoadOptions &options)
    {
        ZoneScoped;
        cloud = {};
        std::ifstream file;
        LasHeader header;
        LasPointLayout layout;
        LasRecords records;
        std::string error;
        std::vector<uint16_t> rgb16;
        if (openLasFile(path, file, header, records, error))
        {
            getLasPointLayout(header.format, layout);
            cloud.pointCount = header.pointCount;
            cloud.pointFormat = header.format;
            cloud.versionMinor = header.versionMinor;
            cloud.compressed = header.compressed;
            cloud.coordinateSystem = records.coordinateSystem;
            const glm::dvec3 low = options.zUpToYUp ? glm::dvec3(header.boundsMin.x, header.boundsMin.z, -header.boundsMax.y) : header.boundsMin;
            const glm::dvec3 high = options.zUpToYUp ? glm::dvec3(header.boundsMax.x, header.boundsMax.z, -header.boundsMin.y) : header.boundsMax;
            cloud.boundsMin = low;
            cloud.boundsMax = high;
            if (options.headerOnly)
                return true;
            // A compressed file can promise more points than it holds: no more than its bytes are reserved.
            std::error_code ignored;
            const auto count = static_cast<size_t>(std::min<uint64_t>(header.pointCount, std::filesystem::file_size(pathFromUtf8(path), ignored)));
            cloud.positions.reserve(count);
            if (options.scalar != PointCloudScalar::NONE)
                cloud.scalars.reserve(count);
            if (layout.rgb >= 0)
                rgb16.reserve(count * 3);
            if (readPoints(file, header, records, layout, options, cloud, rgb16, error))
                packLasColors(cloud, rgb16, hasWideColors(rgb16));
        }
        if (!error.empty())
        {
            spdlog::error("loadPointCloud: '{}' was not read: {}.", path, error);
            cloud = {};
            cloud.error = error;
            return false;
        }
        return true;
    }
}
