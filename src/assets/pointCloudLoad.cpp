#include "assets/lasFormat.h"
#include "platform/paths.h"

#include "spdlog/spdlog.h"
#include "tracy/Tracy.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace rasm
{
    namespace
    {
        constexpr uint64_t BYTES_PER_READ = 16ull << 20;
        // The cloud is held in memory whole: a file that says more points than this is broken, or too large for it.
        constexpr uint64_t MAX_POINTS = 0xFFFFFFFFull;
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
    }

    bool AssetLoader::loadPointCloud(const std::string &path, PointCloudData &cloud, const PointCloudLoadOptions &options)
    {
        ZoneScoped;
        cloud = {};
        const std::string resolved = resolveAssetPath(path);
        std::ifstream file(pathFromUtf8(resolved), std::ios::binary);
        uint8_t bytes[LAS_HEADER_14] = {};
        file.read(reinterpret_cast<char *>(bytes), sizeof(bytes));
        const auto size = static_cast<size_t>(file.gcount());
        const bool opened = file.is_open();
        file.clear();
        LasHeader header;
        std::string error = opened ? "" : "it cannot be read";
        std::error_code sizeError;
        const uint64_t fileSize = std::filesystem::file_size(pathFromUtf8(resolved), sizeError);
        if (error.empty() && !parseLasHeader(bytes, size, header, error))
            file.close();
        if (error.empty() && header.pointCount > MAX_POINTS)
            error = "it has " + std::to_string(header.pointCount) + " points, too many to load at once";
        // A broken header must not make the reader allocate what the file cannot hold: its records and, uncompressed,
        // its points must fit in it. LASzip marks a compressed file by its format's bit 7, or by a record of its own.
        if (error.empty() && (sizeError || header.pointOffset > fileSize))
            error = "it ends before its point records start";
        LasPointLayout layout;
        LasRecords records;
        if (error.empty())
            readLasRecords(file, header, records);
        const bool compressed = header.compressed || !records.laszip.empty();
        if (error.empty() && !records.laszip.empty() && !isLaszipRecordValid(records.laszip, header))
            error = "its LASzip record is broken";
        if (error.empty() && !compressed && header.pointOffset + header.pointCount * static_cast<uint64_t>(header.recordLength) > fileSize)
            error = "it ends before the " + std::to_string(header.pointCount) + " points its header promises";
        if (error.empty())
        {
            getLasPointLayout(header.format, layout);
            cloud.pointFormat = header.format;
            cloud.versionMinor = header.versionMinor;
            cloud.compressed = compressed;
            cloud.coordinateSystem = records.coordinateSystem;
            const glm::dvec3 low = options.zUpToYUp ? glm::dvec3(header.boundsMin.x, header.boundsMin.z, -header.boundsMax.y) : header.boundsMin;
            const glm::dvec3 high = options.zUpToYUp ? glm::dvec3(header.boundsMax.x, header.boundsMax.z, -header.boundsMin.y) : header.boundsMax;
            cloud.boundsMin = low;
            cloud.boundsMax = high;
            const auto count = static_cast<size_t>(std::min<uint64_t>(header.pointCount, fileSize));
            cloud.positions.reserve(count);
            if (options.scalar != PointCloudScalar::NONE)
                cloud.scalars.reserve(count);
        }
        std::vector<uint16_t> rgb16;
        if (layout.rgb >= 0)
            rgb16.reserve(static_cast<size_t>(std::min<uint64_t>(header.pointCount, fileSize)) * 3);
        if (error.empty())
        {
            file.clear();
            file.seekg(0);
            const bool read = compressed ? readLazPoints(file, header, layout, options, header.pointCount, cloud, rgb16, error) : readLasPoints(file, header, layout, options, cloud, rgb16, error);
            if (read)
                packLasColors(cloud, rgb16, hasWideColors(rgb16));
        }
        if (!error.empty())
        {
            spdlog::error("loadPointCloud: '{}' was not read: {}.", resolved, error);
            cloud = {};
            cloud.error = error;
            return false;
        }
        return true;
    }
}
